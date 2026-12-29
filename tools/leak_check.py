#!/usr/bin/env python3
"""Looks for private things in this repo: your real Wi-Fi, keys, places and addresses.

  tools/leak_check.py            every file Git tracks, as it is now
  tools/leak_check.py COMMIT...  every version of every file in these commits (git rev-list arguments)

It reads what to look for from badge-private/, and never prints what it found, only where.
To run it before every push:  git config core.hooksPath tools/hooks
"""
import hashlib, hmac, json, os, re, subprocess, sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import badge_config  # noqa: E402

if __name__ == "__main__":
    try:
        import yaml
    except ImportError:  # ESP-IDF's Python has it.
        if not badge_config.IDF_PYTHON.exists() or Path(sys.executable) == badge_config.IDF_PYTHON:
            sys.exit("Leak check needs Python's yaml package: pip install pyyaml")
        os.execv(badge_config.IDF_PYTHON, [str(badge_config.IDF_PYTHON), __file__, *sys.argv[1:]])

PATTERNS = {"a hardware address": rb"(?i)\b(?:7c:e8:b1|90:da:72)(?::[0-9a-f]{2}){3}\b",
            "a home folder": rb"/(?:Users|home)/(?!you\b|runner\b)[a-z][a-z0-9_-]+/",
            "a private VPN address": rb"\b100\.(?:6[4-9]|[7-9]\d|1[01]\d|12[0-7])\.\d{1,3}\.\d{1,3}\b"}
NEVER = re.compile(r"\.(bin|elf|bwu)$|(^|/)(\.env|config\.yaml|places\.json|update-keys[^/]*\.json|wifi_config\.h)$")


def place_words(config):
    """Names, details and coordinates of places. Rounded coordinates count too."""
    words = set()
    for name, p in config.get("places", {}).items():
        words |= {name, *p.get("aliases", [])}
        for spot in [{**p, "at": p["home"]["at"]}, *p["nearby"]]:
            detail = spot.get("detail", [])
            words |= {spot["name"], *(detail if isinstance(detail, list) else [detail])}
            words |= {f"{x:.{n}f}" for x in spot["at"] for n in (3, 4)} | {str(x) for x in spot["at"]}
        for value in p["status"].values():
            words |= {str(v) for v in (value if isinstance(value, list) else [value])}
    # Other highways and words like these are in every Caltrans page the tests use.
    words = {w for w in words if not re.fullmatch(r"(SR|US|I) \d+", w)} | {p["status"].get("highway", "") for p in config["places"].values()}
    return {w for w in words if len(w) > 3 and "{" not in w and w.lower() not in ("beach", "coast", "downtown")}


def private_words():
    """{what it is: the bytes to look for}"""
    import yaml
    path = badge_config.config_path()
    if not path.is_file():
        sys.exit(f"Leak check needs your private settings to know what to look for: no {path}")
    config = yaml.safe_load(path.read_text())
    example = (badge_config.ROOT / "config.example.yaml").read_text()
    known = place_words(yaml.safe_load(example))
    secrets = set()
    for name, network in config["wifi"].items():
        password = network["password"]
        if password == "keychain":
            try:
                password = badge_config.from_keychain(name)
            except badge_config.ConfigError as error:
                sys.exit(f"Leak check needs every password to know what to look for.\n{error}")
        secrets |= {str(v) for v in (network["ssid"], password) if len(str(v)) > 3}
    addresses, keys = set(), path.parent / "update-keys.json"
    if keys.is_file():
        data = json.loads(keys.read_text())
        for key in data["badges"].values():
            secrets |= {key, hmac.new(bytes.fromhex(key), b"relay token", hashlib.sha256).hexdigest()}
        secrets |= {r["token"] for r in data["relays"].values()}
        addresses = {r["address"] for r in data["relays"].values()}
    email = subprocess.run(["git", "config", "--global", "user.email"], capture_output=True, text=True).stdout.strip()
    if email.endswith("@users.noreply.github.com"):  # GitHub's stand-in address, made to be public.
        email = ""
    return {"a Wi-Fi name, password or key": secrets, "a relay's address": addresses,
            "your email address": {email} - {""},
            "one of your places": {w for w in place_words(config) - known if w.lower() not in example.lower()}}


def git(*arguments):
    return subprocess.run(["git", "-C", str(badge_config.ROOT), *arguments], capture_output=True, check=True).stdout


def contents(commits):
    """(path, bytes) of each file to check."""
    if not commits:
        for path in filter(None, git("ls-files", "-z").decode().split("\0")):
            if (badge_config.ROOT / path).is_file():
                yield path, (badge_config.ROOT / path).read_bytes()
        return
    for line in git("rev-list", "--objects", *commits).decode().splitlines():
        name, _, path = line.partition(" ")
        kind = git("cat-file", "-t", name).strip()
        if kind == b"blob":
            yield path, git("cat-file", "blob", name)
        elif kind == b"commit":
            yield f"(commit {name[:7]}: author or message)", git("cat-file", "commit", name)


def main(commits):
    looking = {what: re.compile(b"|".join(rb"(?<![A-Za-z0-9])" + re.escape(w.encode()) + rb"(?![A-Za-z0-9])"
                                          for w in sorted(words)), re.I if "place" in what else 0)
               for what, words in private_words().items() if words}
    looking |= {what: re.compile(p) for what, p in PATTERNS.items()}
    found = checked = 0
    for path, data in contents(commits):
        checked += 1
        if NEVER.search(path):
            found += 1
            print(f"{path}: this kind of file must never be published")
        for what, pattern in looking.items():
            for match in pattern.finditer(data):
                found += 1
                print(f"{path}:{data.count(10, 0, match.start()) + 1}: {what}")
    print(f"Leak check: {checked} files, {found} problem{'' if found == 1 else 's'}.")
    return found > 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
