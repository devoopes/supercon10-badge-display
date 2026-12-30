"""Commuter rail around Dallas-Fort Worth: DCTA's A-train and Trinity Metro's TEXRail.

Both send rider alerts by email through GovDelivery, which also publishes them as RSS, newest first.
DART's own lines (light rail, Silver Line) and the TRE aren't here: DART's alerts need an API key.
"""
import html, re
from datetime import datetime
from . import has_word, result, tidy

LINES = {"A-train": {"feed": "TXDCTA", "mark": "dcta.net", "phone": "972.221.4600"},
         "TEXRail": {"feed": "TXTRINITY", "mark": "Trinity Metro", "phone": "817.215.8600"}}
PHONE = "DCTA 972.221.4600, Trinity Metro 817.215.8600"
CREDIT = "Transit: DCTA, Trinity Metro"
OPTIONS = {"line": "text"}  # A-train or TEXRail

HOUR = 3600
RECENT = 6 * HOUR  # A delay older than this is over, even if nobody said so.
DAY = 24 * HOUR  # Suspensions and systemwide notices stay up longer.
ABANDONED = 45 * DAY  # Nothing new for this long: the agency has probably moved its alerts elsewhere.
RESOLVED = ("back on schedule", "on time", "resumed", "restored")
SUSPENDED = ("suspended", "suspension", "no service", "bus bridge")
DISRUPTED = ("suspend", "cancel", "no service", "not operat", "not run", "will not", "not be ", "delay", "interrupt",
             "hourly", "modified", "reduced", "closed", "end service", "detour")
INLINE = {"a", "b", "strong", "em", "i", "u", "span", "font"}  # Every other tag ends a line.
PLAIN = str.maketrans({"\u2013": "-", "\u2014": "-", "\u2018": "'", "\u2019": "'", "\u201c": '"', "\u201d": '"', "\u00a0": " "})


def check(options):
    if options["line"] not in LINES:
        raise ValueError(f"line should be {' or '.join(LINES)}, not {options['line']!r}. "
                         "DART light rail, the Silver Line and the TRE publish no alerts without an API key")


def phone(options):
    return LINES[options["line"]]["phone"]


def url(options):
    return f"https://public.govdelivery.com/accounts/{LINES[options['line']]['feed']}/feed.rss"


def plain(text):
    """An email's HTML as lines of plain ASCII."""
    text = re.sub(r"(?s)<style.*?</style>|<!--.*?-->", "", text.replace("<![CDATA[", "").replace("]]>", ""))
    text = " ".join(text.split())
    text = re.sub(r"</?([A-Za-z0-9]*)[^>]*>", lambda m: " " if m[1].lower() in INLINE else "\n", text)
    text = html.unescape(text).translate(PLAIN).encode("ascii", "ignore").decode()
    return [line for line in map(tidy, text.split("\n")) if line]


def sentences(lines):
    return [s for line in lines for s in re.split(r"(?<=[.!?]) ", line)]


def any_of(phrases, text):
    return any(p in text.lower() for p in phrases)


def about_line(line, title, lines):
    """Whether this alert is for the line itself, not a bus route or a notice about everything."""
    if line == "A-train":
        return "a-train" in title.lower() or any("a-train commuter rail" in s.lower() for s in lines)
    after = " ".join(lines).lower().partition("routes affected:")[2]
    return "texrail" in after


def is_resolved(line, title):
    """"TEXR948 is on time" is one train. "All TEXRail trains are on time" is the line."""
    return any_of(RESOLVED, title) and line.lower() in title.lower() and not any_of(("delay", "will", "not "), title)


def describe(line, title, lines):
    if line == "A-train":  # The title only says "A-train Delay".
        start = next((i for i, s in enumerate(lines) if "a-train commuter rail" in s.lower()), None)
        body = sentences(lines[start + 1:]) if start is not None else []
        more = next((s for s in body[1:] if "expect delays" in s.lower()), "")
        return tidy(f"{body[0]} {more}") if body else title
    field = {}
    for name in ("Reason:", "Summary:"):  # "Summary:" is often followed by its text on the next line.
        at = next((i for i, s in enumerate(lines) if s.startswith(name)), None)
        if at is not None:
            following = lines[at + 1] if at + 1 < len(lines) else ""
            field[name] = tidy(lines[at][len(name):]) or ("" if following.startswith("Routes Affected:") else following)
    return field.get("Summary:") or (f"{title}: {field['Reason:']}" if field.get("Reason:") else title)


def notice(line, title, lines):
    """The first sentence of a systemwide notice that says this line, or everything, is disrupted."""
    for s in [title, *sentences(lines)]:
        low = s.lower()
        everything = has_word(low, "all") and "service" in low and "bus" not in low and "on-demand" not in low
        if (line.lower() in low or everything) and any_of(DISRUPTED, low):
            return s
    return ""


def parse(text, options, now):
    line = options["line"]
    head, *items = text.split("<item>")
    if "<rss" not in head or LINES[line]["mark"] not in head:
        raise ValueError("unexpected reply")
    entries, covered, back = [], False, False
    for number, item in enumerate(items):
        if "</item>" not in item:
            break  # Cut off here.
        item = item.partition("</item>")[0]
        sent = datetime.strptime(tidy(re.search(r"<pubDate>(.*?)</pubDate>", item)[1]), "%a, %d %b %Y %H:%M:%S %z")
        age = now - sent.timestamp()
        if number == 0 and age > ABANDONED:
            raise ValueError("no new alerts for weeks")
        if age >= DAY:
            covered = True
            break
        title = " ".join(plain(re.search(r"(?s)<title>(.*?)</title>", item)[1]))
        lines = plain(re.search(r"(?s)<description>(.*?)</description>", item)[1])
        if about_line(line, title, lines):
            if is_resolved(line, title):
                covered = back = True
                break  # Whatever came before is over.
            if any_of(RESOLVED, title) and not any_of(DISRUPTED, title):
                continue  # One train is on time again.
            details = describe(line, title, lines)
            stopped = any_of(SUSPENDED, f"{title} {details}")
            # Trinity Metro's form is only for problems. DCTA's emails can also be plain news.
            level = "severe" if stopped else "alert" if line == "TEXRail" or any_of(DISRUPTED, f"{title} {details}") else "minor"
            if age >= RECENT and not stopped:
                continue
        elif details := notice(line, title, lines):
            level = "alert"
        else:
            continue
        # Alerts are often sent twice, and A-train updates repeat the title with a new delay.
        key = (title if line == "A-train" else details).lower()
        if key not in [e["key"] for e in entries]:
            entries.append({"key": key, "level": level, "text": details, "sent": sent})
    if not entries and not covered:
        raise ValueError("the feed was cut off before it got a day back")
    if not entries:
        return result("clear", "no disruptions reported",
                      [f"{line} trains are back on schedule." if back else f"No recent {line} rider alerts."])
    sent, levels = entries[0]["sent"], [e["level"] for e in entries]
    entries.sort(key=lambda e: ("severe", "alert", "minor").index(e["level"]))  # Then the newest first, as they came.
    texts = [e["text"] for e in entries]
    as_of = f"{sent:%b} {sent.day}, {sent.hour % 12 or 12}:{sent.minute:02} {'PM' if sent.hour >= 12 else 'AM'}"
    if "severe" in levels:
        return result("severe", "service suspended", texts, as_of)
    if "alert" in levels:
        return result("alert", "delays or changes on the line", texts, as_of)
    return result("minor", "service notice for the line", texts, as_of)
