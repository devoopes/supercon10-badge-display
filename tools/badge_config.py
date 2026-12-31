"""Reads config.yaml and writes what the firmware, the previews and the weather page need from it.

config.yaml is private (Wi-Fi passwords, homes), so it lives outside this repo, in the folder
badge-private/ next to it. Set BADGE_CONFIG to use another file. config.example.yaml shows
every setting. Used by ./badge-config, ./push-update, ./screen and the firmware build.
"""
import importlib.resources, json, os, re, subprocess, sys, zoneinfo
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LAYOUTS = sorted(f.stem for f in (ROOT / "firmware/layouts").glob("*.c"))
# ESP-IDF names this folder after the Python it was installed with. Use the newest.
IDF_ENV = max((Path.home() / ".espressif/python_env").glob("idf5.5_py*_env"), key=lambda f: f.stat().st_mtime,
              default=Path.home() / ".espressif/python_env/idf5.5_env")
IDF_PYTHON = IDF_ENV / "bin/python"
sys.path.insert(0, str(ROOT / "relay"))
sys.dont_write_bytecode = True
import sources  # noqa: E402  relay/sources: one module per road or train source

REGIONS, MAX_SCREENS, BULLET = 3, 4, "\x80"  # 0x80 is the bullet in the badge's fonts.
KEYCHAIN = "badge-wifi"  # The Mac Keychain service name; the account is the network's name in config.yaml.
# What a place can show in the corner of its screen, one .c file each in firmware/extras/: its credit, and its settings.
EXTRAS = {"moon": ("Moon: calculated on the badge", {}),
          "tides": ("Tides: NOAA", {"station": r"[0-9A-Z]{7}", "name": r"[ -~]{1,30}"}),
          "lake": ("Lake: Open-Meteo, NOAA GLERL", {"latitude": r"4\d(\.\d+)?", "longitude": r"-[789]\d(\.\d+)?", "name": r"[ -~]{1,30}"})}
LOW_MODEL = ("base", "low", "cloud", "wind", "dew", "up_to")  # In the order of low_model_t in weather.h.
# How long the ink is driven for the quick "Loading" note, in ms. The names are the tests in panel-test/.
FAST = {"off": 0, "f4": 80, "f5": 150, "f6": 230}
NAME = re.compile(r"[a-z0-9-]{1,31}")


class ConfigError(Exception):
    pass


def posix_zone(name, where):
    """The badge's form of a time zone such as America/Chicago: the last line of its time zone file."""
    need(re.fullmatch(r"[A-Za-z]+(/[A-Za-z0-9_+-]+)*", str(name)), where, f"timezone {name!r} should look like America/Chicago")
    data = None
    for folder in zoneinfo.TZPATH:
        if (file := Path(folder) / name).is_file():
            data = file.read_bytes()
            break
    if data is None:  # Windows has no time zone files of its own.
        try:
            data = (importlib.resources.files("tzdata") / "zoneinfo" / name).read_bytes()
        except (ImportError, OSError):
            raise ConfigError(f"{where}: no time zone called {name!r}. (On Windows, first run: python -m pip install tzdata)")
    need(data.startswith(b"TZif"), where, f"{name!r} isn't a time zone")
    return data.rstrip(b"\n").rsplit(b"\n", 1)[1].decode()


def from_keychain(network):
    """A Wi-Fi password kept in the Mac's Keychain. Never print it."""
    run = subprocess.run(["security", "find-generic-password", "-a", network, "-s", KEYCHAIN, "-w"], capture_output=True, text=True)
    if run.returncode:
        raise ConfigError(f"wifi, {network}: no password in the Keychain. Add it with\n"
                          f"  security add-generic-password -U -a {network} -s {KEYCHAIN} -w")
    return run.stdout.removesuffix("\n")


def move_to_keychain():
    """Moves every Wi-Fi password from config.yaml to the Mac's Keychain, and checks each one before removing it."""
    path, config = config_path(), load()
    text = path.read_text()
    for name, network in config["wifi"].items():
        password = network["password"]
        if password in ("", "keychain"):
            continue
        # Through standard input, so the password never shows in the list of running programs.
        quoted = password.replace("\\", "\\\\").replace('"', '\\"')
        subprocess.run(["security", "-i"], input=f'add-generic-password -U -a "{name}" -s {KEYCHAIN} -w "{quoted}"\n',
                       capture_output=True, text=True)
        if from_keychain(name) != password:
            raise ConfigError(f"wifi, {name}: the Keychain gave back something else, so config.yaml still has it")
        line = re.compile(rf"^(  {re.escape(name)}:\s*\{{.*?password:\s*)(\"(?:[^\"\\]|\\.)*\"|'[^']*')", re.M)
        text, count = line.subn(r"\g<1>keychain", text)
        need(count == 1, f"wifi, {name}", "stored in the Keychain, but change its password to keychain in config.yaml yourself")
        write(path, text)
        print(f"{name}: moved")
    left = [n for n, w in config["wifi"].items() if len(w["password"]) >= 8 and w["password"] != "keychain" and w["password"] in text]
    need(not left, "config.yaml", f"still mentions the password of {', '.join(left)} somewhere else, perhaps in a comment")
    load()
    print("No Wi-Fi password is left in config.yaml.")


def private_folder():
    """badge-private/ next to the repo. From a Git worktree, next to the main checkout."""
    beside = [ROOT.parent]
    try:
        common = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "--path-format=absolute", "--git-common-dir"],
                                capture_output=True, text=True, check=True).stdout.strip()
        beside.append(Path(common).parent.parent)
    except (OSError, subprocess.CalledProcessError):
        pass
    return next((b / "badge-private" for b in beside if (b / "badge-private").is_dir()), beside[-1] / "badge-private")


def config_path():
    chosen = os.environ.get("BADGE_CONFIG")
    return Path(chosen).expanduser().resolve() if chosen else private_folder() / "config.yaml"


def load():
    path = config_path()
    if not path.is_file():
        raise ConfigError(f"No config file at {path}\n"
                          f"Copy {ROOT / 'config.example.yaml'} there and fill it in, or set BADGE_CONFIG to your file.")
    try:
        import yaml
    except ImportError:
        raise ConfigError("Python's yaml package is missing. ESP-IDF's Python has it; or: pip install pyyaml")
    try:
        data = yaml.safe_load(path.read_text())
    except yaml.YAMLError as error:
        # Only the position: the message itself could quote a line with a password.
        mark = getattr(error, "problem_mark", None)
        raise ConfigError(f"{path} isn't valid YAML" + (f", near line {mark.line + 1}" if mark else ""))
    try:
        return check(data)
    except ConfigError as error:
        raise ConfigError(f"{path}: {error}")


# Checking ---------------------------------------------------------------------------------------

def need(condition, where, problem):
    if not condition:
        raise ConfigError(f"{where}: {problem}")


def fields(item, where, required, optional=()):
    need(isinstance(item, dict), where, "should be a group of settings")
    for key in item:
        need(key in required or key in optional, where,
             f"unknown setting {key!r}; the choices are {', '.join([*required, *optional])}")
    for key in required:
        need(item.get(key) is not None, where, f"{key} is missing")


def number(value, where, low, high):
    need(isinstance(value, (int, float)) and not isinstance(value, bool) and low <= value <= high, where,
         f"should be a number from {low} to {high}")
    return value


def words(value, where, ft=None):
    """A line of text, given as one string or a list of parts. "{ft}" becomes the elevation."""
    parts = [str(p) for p in (value if isinstance(value, list) else [value])]
    if ft is not None:
        parts = [p.replace("{ft}", f"{ft:,} ft") for p in parts]
    need(parts and all(re.fullmatch(r"[ -~]+", p) for p in parts), where, "should be plain text (no accents or symbols)")
    return parts


def names(value, where, known, what):
    need(isinstance(value, list) and value, where, f"should be a list of {what}")
    for name in value:
        need(name in known, where, f"no {what} called {name!r}; the choices are {', '.join(known)}")
    need(len(set(value)) == len(value), where, "lists something twice")
    return value


def point(item, where):
    at = item["at"]
    need(isinstance(at, list) and len(at) == 2, where, "at should be [latitude, longitude]")
    number(at[0], f"{where}, latitude", -90, 90)
    number(at[1], f"{where}, longitude", -180, 180)
    number(item["elevation_m"], f"{where}, elevation_m", -500, 9000)
    return {"lat": str(at[0]), "lon": str(at[1]),
            "elevation": str(item["elevation_m"]), "ft": round(item["elevation_m"] * 3.28084)}


def check_status(item, where):
    need(isinstance(item, dict) and item.get("kind"), where, "kind is missing")
    try:
        source = sources.load(item["kind"])
    except ValueError as error:
        raise ConfigError(f"{where}: {error}")
    optional = [k for k, rule in source.OPTIONS.items() if "optional" in rule]
    fields(item, where, ["kind", "label", *(k for k in source.OPTIONS if k not in optional)], [*optional, "phone"])
    options = {}
    for key, rule in source.OPTIONS.items():
        value = item.get(key)
        if value is None:
            continue
        need(isinstance(value, list) == rule.startswith("list"), where, f"{key} should be {'a list' if rule.startswith('list') else 'one value'}")
        clean = words(value, f"{where}, {key}")
        need(not any("," in c for c in clean), where, f"{key} can't contain commas")
        options[key] = clean if rule.startswith("list") else clean[0]
    if hasattr(source, "check"):
        try:
            source.check(options)
        except ValueError as error:
            raise ConfigError(f"{where}: {error}")
    return {"kind": item["kind"], "label": words(item["label"], f"{where}, label"), "options": options,
            "phone": words(item.get("phone") or (source.phone(options) if hasattr(source, "phone") else source.PHONE), f"{where}, phone")[0]}


def check_place(name, item):
    where = f"places, {name}"
    need(NAME.fullmatch(str(name)), where, "names are up to 31 lowercase letters, digits and dashes")
    fields(item, where, ["name", "detail", "home", "nearby", "heat_f", "status"],
           ["aliases", "web_detail", "gust_mph", "nws_alerts", "extra", "low_model"])
    fields(item["home"], f"{where}, home", ["at", "elevation_m"])
    need(isinstance(item["nearby"], list) and len(item["nearby"]) == REGIONS, where, f"nearby needs exactly {REGIONS} places")
    home, nearby = point(item["home"], f"{where}, home"), []
    for number_, region in enumerate(item["nearby"], 1):
        spot = f"{where}, nearby {number_}"
        fields(region, spot, ["name", "detail", "at", "elevation_m"])
        p = point(region, spot)
        nearby.append({**p, "name": words(region["name"], spot)[0], "detail": words(region["detail"], spot, p["ft"])})
    model = item.get("low_model")
    if model is not None:
        fields(model, f"{where}, low_model", LOW_MODEL)
        model = [float(number(model[k], f"{where}, low_model, {k}", -200, 200)) for k in LOW_MODEL]
    extra = item.get("extra", {"kind": "moon"})
    need(isinstance(extra, dict) and extra.get("kind") in EXTRAS, f"{where}, extra", f"kind should be one of {', '.join(EXTRAS)}")
    options = EXTRAS[extra["kind"]][1]
    fields(extra, f"{where}, extra", ["kind", *options])
    for key, pattern in options.items():
        need(re.fullmatch(pattern, str(extra[key])), f"{where}, extra", f"{key} doesn't look right; config.example.yaml shows one")
    extra = {k: str(v) for k, v in extra.items()}
    need(isinstance(item.get("nws_alerts", False), bool), where, "nws_alerts should be true or false")
    return {"name": words(item["name"], where)[0], "detail": words(item["detail"], where, home["ft"]),
            "web_detail": words(item.get("web_detail", item["detail"]), where, home["ft"]),
            "aliases": [str(a) for a in item.get("aliases", [])], "home": home, "nearby": nearby,
            "heat": number(item["heat_f"], f"{where}, heat_f", -100, 200),
            "gust": number(item.get("gust_mph", 0), f"{where}, gust_mph", 0, 300),
            "nws_alerts": item.get("nws_alerts", False), "extra": extra, "low_model": model, "status": check_status(item["status"], f"{where}, status")}


def check(data):
    fields(data, "The file", ["wifi", "places", "badges"], ["relays", "ntp_server"])
    wifi, places, badges, relays = {}, {}, {}, {}
    for name, item in data["wifi"].items():
        where = f"wifi, {name}"
        fields(item, where, ["ssid", "password"])
        for key, low, high in (("ssid", 1, 32), ("password", 8, 63)):
            value = item[key]
            if key == "password" and value == "keychain":
                continue  # Read from the Keychain when a badge is built.
            need(isinstance(value, str), where, f"{key} needs quotes around it")
            size = len(value.encode())
            need(low <= size <= high or (key == "password" and size == 0), where, f"{key} should be {low} to {high} characters")
        wifi[name] = {"ssid": item["ssid"], "password": item["password"]}
    for name, item in data["places"].items():
        places[name] = check_place(name, item)
    called = [n for name, p in places.items() for n in [name, *p["aliases"]]]
    for name in called:
        need(called.count(name) == 1, f"places, {name}", "that name or alias is used twice")
    for name, item in data["badges"].items():
        where = f"badges, {name}"
        need(re.fullmatch(r"[a-z0-9-]{1,15}", str(name)), where, "names are up to 15 lowercase letters, digits and dashes")
        fields(item, where, ["screens", "wifi"], ["start", "layout", "relay", "relay_address", "test_sleep_seconds", "fast", "timezone"])
        screens = names(item["screens"], f"{where}, screens", places, "place")
        need(len(screens) <= MAX_SCREENS, where, f"a badge can have up to {MAX_SCREENS} screens")
        start = item.get("start", screens[0])
        need(start in screens, where, f"start is {start!r}, which isn't one of its screens")
        layout = item.get("layout", "classic")
        need(layout in LAYOUTS, where, f"no layout called {layout!r}; the choices are {', '.join(LAYOUTS)}")
        fast = item.get("fast") or "off"  # YAML reads a bare off as false.
        need(fast in FAST, where, f"no fast setting called {fast!r}; the choices are {', '.join(FAST)}")
        zone = item.get("timezone", "")
        posix = posix_zone(zone, where) if zone else ""
        address = str(item.get("relay_address", ""))
        need(re.fullmatch(r"[0-9.]*(:\d+)?", address) and len(address) < 32, where, "relay_address should look like 192.0.2.1:3139")
        badges[name] = {"screens": screens, "start": start, "layout": layout, "wifi": names(item["wifi"], f"{where}, wifi", wifi, "network"),
                        "relay": item.get("relay"), "relay_address": address, "fast": fast,
                        "timezone": zone, "posix_zone": posix,
                        "test_sleep_seconds": number(item.get("test_sleep_seconds", 0), where, 0, 86400)}
    for name, item in (data.get("relays") or {}).items():
        fields(item, f"relays, {name}", ["places"])
        relays[name] = {"places": names(item["places"], f"relays, {name}, places", places, "place")}
    return {"wifi": wifi, "places": places, "badges": badges, "relays": relays,
            "ntp_server": str(data.get("ntp_server", "pool.ntp.org"))}


# Writing C ----------------------------------------------------------------------------------------

def c(text):
    """A C string. Everything unusual becomes an octal escape, so any password is safe."""
    data = text.replace(BULLET, "\0").encode().replace(b"\0", b"\x80")
    return '"' + "".join(chr(b) if 32 <= b < 127 and chr(b) not in '"\\?' else f"\\{b:03o}" for b in data) + '"'


def symbol(name):
    return "place_" + name.replace("-", "_")


def c_place(name, p):
    points, status = [p["home"], *p["nearby"]], p["status"]
    source = sources.load(status["kind"])
    bullet = f"  {BULLET}  "
    credit = "Weather: Open-Meteo (CC BY 4.0)" + (" + NWS alerts" if p["nws_alerts"] else "")
    column = lambda key: c(",".join(q[key] for q in points))
    alerts = [c(f"{q['lat']},{q['lon']}") if p["nws_alerts"] else "NULL" for q in points]
    options = "".join(f"    {{{c(k)}, {c(','.join(v) if isinstance(v, list) else v)}}},\n" for k, v in status["options"].items())
    extras = "".join(f"    {{{c(k)}, {c(v)}}},\n" for k, v in p["extra"].items() if k != "kind")
    model = (f"static const low_model_t {symbol(name)}_low_model = {{{', '.join(f'{v}f' for v in p['low_model'])}}};\n"
             if p["low_model"] else "")
    last = "Lows: adjusted for this spot" if p["low_model"] and p["extra"]["kind"] == "moon" else EXTRAS[p["extra"]["kind"]][0]
    return f"""
extern const source_t source_{status['kind']};
static const option_t {symbol(name)}_options[] = {{
{options}    {{0}},
}};
extern const extra_t extra_{p['extra']['kind']};
static const option_t {symbol(name)}_extra[] = {{
{extras}    {{0}},
}};
{model}const location_t {symbol(name)} = {{
    .id = {c(name)},
    .name = {c(p['name'].upper())},
    .detail = {c(bullet.join(p['detail']))},
    .latitudes = {column('lat')},
    .longitudes = {column('lon')},
    .elevations = {column('elevation')},
    .region_names = {{{', '.join(c(q['name']) for q in p['nearby'])}}},
    .region_details = {{{', '.join(c(bullet.join(q['detail'])) for q in p['nearby'])}}},
    .alert_points = {{{', '.join(alerts)}}},
    .extra = &extra_{p['extra']['kind']},
    .extra_options = {symbol(name)}_extra,
    .low_model = {f"&{symbol(name)}_low_model" if p['low_model'] else 'NULL'},
    .heat_f = {p['heat']},
    .gust_mph = {p['gust']},
    .source = &source_{status['kind']},
    .options = {symbol(name)}_options,
    .status_url = {c(source.url(status['options']))},
    .status_label = {c(bullet.join(status['label']).upper())},
    .status_phone = {c(status['phone'])},
    .credits = {c(f"   {BULLET}   ".join([credit, source.CREDIT, last]))},
}};
"""


def write(path, text):
    """Only when it changed, so builds don't redo work. Readable by this user only."""
    if path.exists() and path.read_text() == text:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    path.unlink(missing_ok=True)
    with os.fdopen(os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "w") as f:
        f.write(text)


NOTE = "// Written by badge-config from config.yaml. Private: don't commit it. Edits here are lost.\n"


def places_c(config, chosen):
    return NOTE + '#include "location.h"\n' + "".join(c_place(n, config["places"][n]) for n in chosen)


def write_badge(config, name, folder):
    if name not in config["badges"]:
        raise ConfigError(f"No badge called {name!r}. The choices are {', '.join(config['badges'])}")
    badge = config["badges"][name]
    def password(network):
        stored = config["wifi"][network]["password"]
        if stored != "keychain":
            return stored
        found = from_keychain(network)
        need(len(found.encode()) <= 63, f"wifi, {network}", "the password in the Keychain is too long")
        return found

    networks = ", ".join(f"{{{c(config['wifi'][n]['ssid'])}, {c(password(n))}}}" for n in badge["wifi"])
    write(folder / "places.c", places_c(config, badge["screens"]))
    write(folder / "badge_config.h", NOTE + "#pragma once\n#include \"layout.h\"\n"
          + "extern const location_t " + ", ".join(map(symbol, badge["screens"])) + ";\n"
          f"extern const layout_t layout_{badge['layout']};\n#define BADGE_LAYOUT layout_{badge['layout']}\n"
          f"#define BADGE_PLACES {{{', '.join('&' + symbol(s) for s in badge['screens'])}}}\n"
          f"#define DEFAULT_SCREEN {badge['screens'].index(badge['start']) + 1}\n"
          f"#define WIFI_NETWORKS {{{networks}}}\n#define NTP_SERVER {c(config['ntp_server'])}\n"
          f"#define TEST_SLEEP_SECONDS {badge['test_sleep_seconds']}\n"
          f"#define BADGE_TIMEZONE {c(badge['posix_zone'])}  // {badge['timezone'] or 'the start place'}\n"
          f"#define FAST_DRIVE_MS {FAST[badge['fast']]}  // {badge['fast']}\n")


def write_preview(config, folder):
    write(folder / "places.c", places_c(config, config["places"]))
    write(folder / "places.h", NOTE + "#pragma once\n#include \"layout.h\"\n"
          + "extern const location_t " + ", ".join(map(symbol, config["places"])) + ";\n"
          "extern const layout_t " + ", ".join("layout_" + n for n in LAYOUTS) + ";\n"
          "static const struct { const char *name; const layout_t *layout; } layout_names[] = {"
          + ", ".join(f"{{{c(n)}, &layout_{n}}}" for n in LAYOUTS) + "};\n"
          "static const struct { const char *name; const location_t *location; } place_names[] = {\n"
          + "".join(f"    {{{c(n)}, &{symbol(name)}}},\n" for name, p in config["places"].items() for n in [name, *p["aliases"]])
          + "};\n")


def web_places(config, relay=None):
    """What the weather page needs: no Wi-Fi, passwords or badges."""
    chosen = config["relays"][relay]["places"] if relay in config["relays"] else list(config["places"])
    result = []
    for name in chosen:
        p = config["places"][name]
        points, column = [p["home"], *p["nearby"]], lambda key: ",".join(q[key] for q in points)
        result.append({"name": p["name"], "detail": ", ".join(p["web_detail"]), "heat": p["heat"], "gust": p["gust"],
                       "latitude": column("lat"), "longitude": column("lon"), "elevation": column("elevation"),
                       "regions": [q["name"] for q in p["nearby"]],
                       "alert_points": [f"{q['lat']},{q['lon']}" for q in points] if p["nws_alerts"] else [],
                       "extra": p["extra"], "low_model": p["low_model"],
                       "status": {**p["status"], "label": ", ".join(p["status"]["label"])}})
    return json.dumps(result, indent=1) + "\n"


def summary(config, badge):
    b = config["badges"][badge]
    lines = [f"{badge}: Wi-Fi {', '.join(b['wifi'])}; relay {b['relay'] or 'none'}; {b['layout']} layout; fast {b['fast']}; time zone {b['timezone'] or 'of its start place'}"]
    for i, name in enumerate(b["screens"], 1):
        p, s = config["places"][name], config["places"][name]["status"]
        options = "; ".join(f"{k} {', '.join(v) if isinstance(v, list) else v}" for k, v in s["options"].items() if k != "landmarks")
        lines.append(f"  {i}{' (start)' if name == b['start'] else ''} {name}: {s['kind']}, {options}"
                     + (" + NWS alerts" if p["nws_alerts"] else ""))
    return "\n".join(lines)


USAGE = """Checks config.yaml and writes files from it. The builds run this for you.

  ./badge-config check              check the file and show what every badge will have
  ./badge-config path               where the file is
  ./badge-config keychain           move the Wi-Fi passwords from the file to the Mac's Keychain
  ./badge-config places [RELAY]     print the weather page's places.json (no passwords)
  ./badge-config firmware BADGE DIR write a badge's C files (used by the firmware build)
  ./badge-config preview DIR        write the C files for ./screen
"""


def main(arguments):
    match arguments:
        case ["path"]: print(config_path())
        case ["keychain"]: move_to_keychain()
        case ["check"]:
            config = load()
            print(f"{config_path()} is fine.\n")
            print("\n".join(summary(config, b) for b in config["badges"]))
        case ["places", *relay] if len(relay) < 2:
            config = load()
            if relay and relay[0] not in config["relays"]:
                raise ConfigError(f"No relay called {relay[0]!r} under relays")
            print(web_places(config, *relay), end="")
        case ["firmware", badge, folder]:
            config = load()
            write_badge(config, badge, Path(folder))
            print(summary(config, badge))
        case ["preview", folder]: write_preview(load(), Path(folder))
        case _: sys.exit(USAGE)


def run(arguments):
    try:
        main(arguments)
    except ConfigError as error:
        sys.exit(f"Config problem: {error}")
