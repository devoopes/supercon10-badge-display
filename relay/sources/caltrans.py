"""Caltrans highway conditions, for any California state route, US route or interstate."""
import html, re
from . import has_word, result, tidy

PHONE = "1-800-427-7623"
CREDIT = "Road: Caltrans"
OPTIONS = {"highway": "text", "landmarks": "list, optional", "watch": "list, optional"}


def check(options):
    if not re.fullmatch(r"(SR|US|I) \d+", options["highway"]):
        raise ValueError(f"highway must look like SR 1, US 50 or I 5, not {options['highway']!r}")
    landmarks, watch = options.get("landmarks", []), options.get("watch", [])
    if watch and (len(watch) != 2 or any(w not in landmarks for w in watch)):
        raise ValueError("watch needs two names from landmarks: where the stretch starts and ends")
    if watch and landmarks.index(watch[0]) > landmarks.index(watch[1]):
        raise ValueError("watch must be in the same order as landmarks")


def url(options):
    return "https://roads.dot.ca.gov/?roadnumber=" + options["highway"].split()[1]


def reports(text, highway):
    """Each <p> under the highway's <h3> is one report, sometimes after an [AREA] heading."""
    start = re.search(rf"<h3[^>]*>\s*{re.escape(highway)}\s*</h3>", text, re.I)
    if not start:
        raise ValueError(f"{highway} not found on the page")
    section = re.split(r"<h3|<hr|Back to Top", text[start.end():], maxsplit=1, flags=re.I)[0]
    for block in re.split(r"<p(?:\s[^>]*)?>", section, flags=re.I)[1:]:
        block = re.sub(r"<strong.*?</strong>", " ", block, flags=re.S | re.I)
        block = tidy(html.unescape(re.sub(r"<[^>]*>", " ", block)))
        if block:
            yield block


CLEAR, RAMP, RESTRICTED, SNOW, CHAINS, CLOSED = range(6)
VERDICTS = {CLEAR: ("clear", "no restrictions reported"), RAMP: ("minor", "only ramp closures reported"),
            RESTRICTED: ("alert", "restrictions reported"), SNOW: ("severe", "snow or ice conditions"),
            CHAINS: ("severe", "chain controls in effect"), CLOSED: ("severe", "closed")}


def judge(report):
    upper = report.upper()
    # "The off-ramp to Main St is closed" isn't the road; "Is closed from the off-ramp" is. Each
    # "closed" is judged by the words before it, so a closed ramp can't hide a closed road.
    ramp = False
    for before in upper.split("CLOSED")[:-1]:
        ramp = any(has_word(before, w) for w in ("RAMP", "RAMPS", "CONNECTOR", "CONNECTORS"))
        if not ramp:
            return CLOSED
    if "CHAIN" in upper:
        return CHAINS
    if "SNOW" in upper or has_word(upper, "ICE") or has_word(upper, "ICY"):
        return SNOW
    if ramp:
        return RAMP
    return CLEAR if "NO TRAFFIC RESTRICTIONS" in upper else RESTRICTED


def nearby(report, landmarks, watch):
    """Whether a report touches the watched stretch. If its place isn't recognized, it does."""
    upper = report.upper()
    found = [i for i, name in enumerate(landmarks) if has_word(upper, name.upper())]
    if not watch or not found:
        return True
    # "5 mi east of Meyers" may be past the next landmark, so allow one more each way.
    spare = 1 if has_word(upper, "MI") else 0
    return found[0] - spare <= landmarks.index(watch[1]) and found[-1] + spare >= landmarks.index(watch[0])


def parse(text, options, now):
    as_of = re.search(r"latest reported as of ([^<]*)", text)
    as_of = tidy(as_of.group(1)).removesuffix(".") if as_of else ""
    found = [(judge(report), report) for report in reports(text, options["highway"])]
    if not found:
        raise ValueError("no reports on the page")
    here, elsewhere = [], []
    for verdict, report in found:
        if verdict == CLEAR or nearby(report, options.get("landmarks", []), options.get("watch", [])):
            here.append((verdict, report))
        else:
            elsewhere.append(report)
    here.sort(key=lambda item: -item[0])
    worst = here[0][0] if here else CLEAR
    if worst == CLEAR and elsewhere:
        return result("minor", "no restrictions on this stretch", ["Elsewhere: " + r for r in elsewhere], as_of)
    texts = [report for verdict, report in here if verdict != CLEAR] or [here[0][1]]
    return result(*VERDICTS[worst], texts, as_of)
