"""LA Metro rail alerts: the JSON behind metro.net's alerts page (GTFS-realtime style, undocumented)."""
import json
from . import first_sentence, result, tidy

PHONE = "323.GO.METRO (323.466.3876)"
CREDIT = "Transit: LA Metro service alerts"
OPTIONS = {"line": "text", "stops": "list, optional"}  # Route ID, e.g. 804; the start of each stop ID, e.g. 80139
WINDOW = 48 * 3600  # Alerts active now or starting within this window.


def check(options):
    for value in [options["line"], *options.get("stops", [])]:
        if not value.isdigit():
            raise ValueError(f"line and stops are Metro's numbers, like 804 and 80139, not {value!r}")


def url(options):
    return "https://go.metro.net/api/alerts"


def parse(text, options, now):
    line, stops = options["line"], tuple(options.get("stops", []))
    station = "a local station" if len(stops) > 1 else "your station"
    alerts = json.loads(text)
    if not isinstance(alerts, list):
        raise ValueError("unexpected Metro reply")
    entries = []
    for alert in alerts:
        entities = [e for e in alert.get("informedEntities") or [] if e.get("routeId") == line]
        if not entities:
            continue
        here = bool(stops) and any(str(e.get("stopId") or "").startswith(stops) for e in entities)
        period = alert.get("activePeriod") or {}
        start, end = period.get("start") or 0, period.get("end") or 0
        if (end and end <= now) or start >= now + WINDOW:
            continue
        minor = alert.get("effect") == "ACCESSIBILITY_ISSUE"
        if minor and not here:
            continue  # Elevators and escalators elsewhere don't matter here.
        entries.append({"here": here, "minor": minor, "now": start <= now, "start": start,
                        "stopped": alert.get("effect") == "NO_SERVICE",
                        "text": (f"At {station}: " if here else "") + tidy(alert.get("headerText")) + ": " +
                                first_sentence(alert.get("descriptionText"))})
    entries.sort(key=lambda e: (not e["here"], e["minor"], not e["now"], e["start"]))
    major = [e for e in entries if not e["minor"]]
    texts = [e["text"] for e in major or entries]
    if any(e["stopped"] and e["here"] for e in major):
        return result("severe", f"no service at {station}", texts)
    if any(e["stopped"] for e in major):
        return result("severe", "no service on part of the line", texts)
    if any(e["here"] for e in major):
        return result("minor", f"service change at {station}", texts)  # Trains still run: black.
    if major:
        return result("minor", f"{len(major)} service disruption{'' if len(major) == 1 else 's'} on the line", texts)
    if entries:
        return result("minor", "no major disruptions", texts)
    return result("clear", "no disruptions reported", ["No service alerts on this line now or in the next 48 hours."])
