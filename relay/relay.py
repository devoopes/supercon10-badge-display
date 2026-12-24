"""Badge update relay: holds a firmware update until its badge next wakes and asks.

Python standard library only. Files it keeps in DATA (a Docker volume):
  <badge>.json  token hash, last check-in, waiting version
  <badge>.bwu   the waiting package, encrypted by ./push-update; the relay can't read it
  checkins-<year>.log  one line per check-in (UTC), never deleted: well under 1 MB a year

With WEBSITE=on it also serves the weather page from website.py at /.
"""
import hashlib, hmac, json, os, re, socket, sys, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

PORT = 3139
OLD_PORT = 8787  # Badge firmware from before 2026-12-24 looks here. OLD_PORT=on answers it too.
DATA = Path(os.environ.get("DATA", "/data"))
ADMIN = os.environ.get("RELAY_TOKEN", "")
MAX_PACKAGE = 4 * 1024 * 1024
BADGE = re.compile(r"[a-z0-9-]{1,15}")
VERSION = re.compile(r"[A-Za-z0-9._-]{1,31}")
# The page may load nothing from anywhere else.
PAGE_HEADERS = [("Cache-Control", "no-cache"), ("X-Content-Type-Options", "nosniff"), ("Content-Security-Policy",
    "default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; connect-src 'self'; "
    "base-uri 'none'; form-action 'none'; frame-ancestors 'none'")]
lock = threading.Lock()
website = None  # The optional weather page; see start_website()


def digest(text):
    return hashlib.sha256(text.encode()).hexdigest()


def load(badge):
    try:
        return json.loads((DATA / f"{badge}.json").read_text())
    except FileNotFoundError:
        return None


def write(path, content):
    temporary = path.with_suffix(".tmp")
    with open(temporary, "wb") as f:
        f.write(content)
        f.flush()
        os.fsync(f.fileno())
    temporary.replace(path)


def save(badge, record):
    write(DATA / f"{badge}.json", json.dumps(record, indent=1).encode())


def summary(badge, record):
    """What anyone on the network may see: no tokens, nothing from inside the firmware."""
    seen, waiting = record.get("seen", {}), record.get("waiting")
    running = seen.get("version")
    if not seen:
        state = "never checked in"
    elif waiting and running == waiting:
        state = "on trial" if seen.get("trial") else "up to date"
    elif waiting and seen.get("failed") == waiting:
        state = f"failed {seen.get('tries')} of 3 tries; running the old version"
    elif waiting:
        state = "update waiting"
    else:
        state = "nothing to send"
    return {"badge": badge, "state": state, "running": running, "waiting": waiting,
            "battery_volts": round(seen["battery_mv"] / 1000, 2) if seen.get("battery_mv", -1) > 0 else None,
            "wifi_dbm": seen.get("rssi"), "last_seen": seen.get("time")}


def log_checkin(summary):
    """The history. A full disk must never stop badge updates, so a failure here is only printed."""
    volts, wifi = summary["battery_volts"], summary["wifi_dbm"]
    version = " ".join(summary["running"].split())  # A line break here would split the entry.
    line = "  ".join([summary["last_seen"][:19] + "Z", f"{summary['badge']:<15}", f"{version:<22}",
                      f"{volts:.2f} V" if volts else "     -", f"{wifi:>4} dBm", summary["state"]])
    try:
        with open(DATA / f"checkins-{summary['last_seen'][:4]}.log", "a", encoding="utf-8") as f:
            f.write(line + "\n")
    except OSError as error:
        print("check-in log:", error, flush=True)


class Handler(BaseHTTPRequestHandler):
    server_version, sys_version = "badge-relay", ""
    timeout = 60

    def log_request(self, code="-", size="-"):
        if self.path != "/v1/status" or code != 200:  # Docker's health check asks every minute.
            super().log_request(code, size)

    def reply(self, status, body=None, kind="application/json", headers=()):
        content = body if isinstance(body, bytes) else json.dumps(body if body is not None else {}).encode()
        self.send_response(status)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(content)))
        self.send_header("Connection", "close")
        for name, value in headers:
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(content)
        self.close_connection = True

    def bearer(self):
        scheme, _, token = self.headers.get("Authorization", "").partition(" ")
        return token if scheme == "Bearer" else ""

    def body(self, limit):
        try:
            size = int(self.headers.get("Content-Length", ""))
        except ValueError:
            size = -1
        if not 0 <= size <= limit:
            self.reply(413, {"error": "missing or too large"})
            return None
        content = self.rfile.read(size)
        if len(content) != size:
            self.reply(400, {"error": "incomplete"})
            return None
        return content

    def admin(self):
        if hmac.compare_digest(self.bearer().encode(), ADMIN.encode()):
            return True
        self.reply(401, {"error": "wrong relay token"})
        return False

    def badge_record(self, badge):
        record = load(badge) if BADGE.fullmatch(badge) else None
        if record and hmac.compare_digest(digest(self.bearer()), record["token"]):
            return record
        self.reply(401, {"error": "unknown badge or wrong token"})
        return None

    def do_GET(self):
        parts = self.path.strip("/").split("/")
        if parts == ["v1", "status"]:
            with lock:
                badges = [summary(p.stem, json.loads(p.read_text())) for p in sorted(DATA.glob("*.json"))]
            return self.reply(200, {"badges": {b["badge"]: b for b in badges}})
        if len(parts) == 4 and parts[:2] == ["v1", "badge"] and parts[3] == "firmware":
            with lock:
                record = self.badge_record(parts[2])
                if not record:
                    return
                package = DATA / f"{parts[2]}.bwu"
                content = package.read_bytes() if record.get("waiting") and package.exists() else None
            if content is None:
                return self.reply(404, {"error": "nothing waiting"})
            return self.reply(200, content, "application/octet-stream")
        if website and self.path == "/":
            return self.reply(200, website.PAGE, "text/html; charset=utf-8", PAGE_HEADERS)
        if website and parts == ["weather.json"]:
            return self.reply(200, website.snapshot(), headers=[("Cache-Control", "no-store")])
        self.reply(404, {"error": "not found"})

    def do_POST(self):
        parts = self.path.strip("/").split("/")
        if len(parts) != 4 or parts[:2] != ["v1", "badge"] or parts[3] != "checkin":
            return self.reply(404, {"error": "not found"})
        content = self.body(1024)
        if content is None:
            return
        try:
            report = json.loads(content)
            seen = {"version": str(report["version"])[:31], "trial": bool(report["trial"]),
                    "battery_mv": int(report["battery_mv"]), "rssi": int(report["rssi"]),
                    "failed": str(report["failed"])[:31], "tries": int(report["tries"])}
        except (ValueError, KeyError, TypeError):
            return self.reply(400, {"error": "bad check-in"})
        with lock:
            record = self.badge_record(parts[2])
            if not record:
                return
            record["seen"] = {**seen, "time": time.strftime("%Y-%m-%dT%H:%M:%S+00:00", time.gmtime())}
            save(parts[2], record)
            state = summary(parts[2], record)
            log_checkin(state)
        self.log_message("%s: %s, running %s", parts[2], state["state"], seen["version"])
        self.reply(200, {"version": record.get("waiting") or ""})

    def do_PUT(self):
        """Admin: register a badge (its token), or leave a package for it."""
        parts = self.path.strip("/").split("/")
        if len(parts) != 4 or parts[:2] != ["v1", "admin"] or not BADGE.fullmatch(parts[2]):
            return self.reply(404, {"error": "not found"})
        if not self.admin():
            return
        badge, what = parts[2], parts[3]
        content = self.body(MAX_PACKAGE)
        if content is None:
            return
        with lock:
            record = load(badge)
            if what == "token":
                record = record or {}
                record["token"] = digest(content.decode("ascii", "replace"))
            elif what == "firmware":
                version = content[20:52].rstrip(b"\0").decode("ascii", "replace")
                if not record:
                    return self.reply(404, {"error": "badge not registered"})
                if content[:4] != b"BWU1" or content[4:20].rstrip(b"\0") != badge.encode() or not VERSION.fullmatch(version):
                    return self.reply(400, {"error": "not a package for this badge"})
                write(DATA / f"{badge}.bwu", content)
                record["waiting"] = version
            else:
                return self.reply(404, {"error": "not found"})
            save(badge, record)
            self.reply(200, summary(badge, record))

    def do_DELETE(self):
        """Admin: cancel a waiting package."""
        parts = self.path.strip("/").split("/")
        if len(parts) != 4 or parts[:2] != ["v1", "admin"] or parts[3] != "firmware" or not BADGE.fullmatch(parts[2]):
            return self.reply(404, {"error": "not found"})
        if not self.admin():
            return
        with lock:
            record = load(parts[2])
            if not record:
                return self.reply(404, {"error": "badge not registered"})
            record["waiting"] = None
            save(parts[2], record)
            (DATA / f"{parts[2]}.bwu").unlink(missing_ok=True)
            self.reply(200, summary(parts[2], record))


def answer_discovery(port):
    """Badges broadcast "badge-relay?" to find the relay, so its address can change."""
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("", port))
    while True:
        try:
            question, sender = sock.recvfrom(64)
            if question == b"badge-relay?":
                sock.sendto(b"badge-relay!", sender)
        except OSError as error:
            print("discovery:", error, flush=True)
            time.sleep(1)


def start_website():
    """A broken page must never stop badge updates, so any failure here only turns the page off."""
    global website
    try:
        import website as module
        module.start()
        website = module
        print("weather page is on", flush=True)
    except Exception as error:
        print("weather page is off:", repr(error), flush=True)


if __name__ == "__main__":
    if len(ADMIN) < 20:
        sys.exit("RELAY_TOKEN is missing. Run ./push-update relay, then copy the .env it writes here.")
    DATA.mkdir(parents=True, exist_ok=True)
    ports = [PORT] + ([OLD_PORT] if os.environ.get("OLD_PORT", "").strip().lower() == "on" else [])
    servers = [ThreadingHTTPServer(("", port), Handler) for port in ports]
    for port in ports:
        threading.Thread(target=answer_discovery, args=(port,), daemon=True).start()
    if os.environ.get("WEBSITE", "").strip().lower() == "on":
        start_website()
    print("badge relay listening on port", " and ".join(map(str, ports)), flush=True)
    for server in servers[1:]:
        threading.Thread(target=server.serve_forever, daemon=True).start()
    servers[0].serve_forever()
