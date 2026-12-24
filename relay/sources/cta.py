"""Chicago 'L' alerts, from the CTA Customer Alerts API (no key needed)."""
import json, re
from . import first_sentence, result, tidy

PHONE = "1-888-YOUR-CTA (1-888-968-7282)"
CREDIT = "Transit: CTA Customer Alerts"
OPTIONS = {"routes": "list", "stations": "list, optional"}  # e.g. [Red, Brn]; station map IDs, e.g. 40380
ROUTES = {"Red": "Red", "Blue": "Blue", "Brn": "Brown", "G": "Green", "Org": "Orange", "P": "Purple",
          "Pink": "Pink", "Y": "Yellow"}


def check(options):
    if wrong := [r for r in options["routes"] if r not in ROUTES]:
        raise ValueError(f"unknown CTA route {wrong[0]!r}; the choices are {', '.join(ROUTES)}")


def url(options):
    return ("https://www.transitchicago.com/api/1.0/alerts.aspx?outputType=JSON&activeonly=true&routeid="
            + ",".join(options["routes"]).lower())


def parse(text, options, now):
    routes, stations = options["routes"], options.get("stations", [])
    reply = json.loads(text)["CTAAlerts"]
    alerts = reply.get("Alert") or []
    if not alerts and str(reply.get("ErrorCode")) not in ("0", "50"):  # 50: no alerts match.
        raise ValueError(f"CTA error {reply.get('ErrorCode')}")
    entries = []
    for alert in alerts if isinstance(alerts, list) else [alerts]:
        services = (alert.get("ImpactedService") or {}).get("Service") or []
        if isinstance(services, dict):
            services = [services]  # A single service isn't wrapped in a list.
        on_route = any(s.get("ServiceType") == "R" and s.get("ServiceId") in routes for s in services)
        local = any(s.get("ServiceType") == "T" and s.get("ServiceId") in stations for s in services)
        if not on_route and not local:
            continue
        digits = re.match(r"\s*\d+", str(alert.get("SeverityScore") or ""))
        score = int(digits.group()) if digits else 0
        major = alert.get("MajorAlert") == "1" or score >= 70
        minor = alert.get("Impact") == "Elevator Status" or score < 35
        if not local and minor and not major:
            continue  # Away from the chosen stations, only real service problems count.
        entries.append({"local": local, "major": major, "minor": minor, "score": score,
                        "text": tidy(alert.get("Headline")) + ": " + first_sentence(alert.get("ShortDescription"))})
    entries.sort(key=lambda e: (e["minor"], not e["local"], -e["score"]))
    serious, texts = [e for e in entries if not e["minor"]], [e["text"] for e in entries]
    if any(e["major"] for e in serious):
        return result("severe", "major delays or suspension", texts)
    if any(e["local"] for e in serious):
        return result("alert", "service change at a local station", texts)
    if serious:
        return result("alert", f"{len(serious)} service disruption{'' if len(serious) == 1 else 's'} on the lines", texts)
    if entries:
        return result("minor", "no major disruptions", texts)
    lines = [ROUTES[r] for r in routes]
    lines = " or ".join(filter(None, [", ".join(lines[:-1]), lines[-1]]))
    return result("clear", "no disruptions reported", [f"No {lines} Line alerts right now."])
