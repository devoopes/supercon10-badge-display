"""Home weather page: what the badges show, for all three places at once, plus the moon.

Optional: relay.py starts this only when WEBSITE=on. Python standard library only.
It fetches only when someone opens the page, and keeps the last good copy, so a source that
fails shows older data with its time. Nothing here touches badge updates.

The places come from /config/places.json, which badge-config writes from config.yaml. The road and
train rules are in sources/, one module each. The moon and meteor math mirrors the badge's C code
in firmware/main; change both together. Tides, lakes and adjusted lows are in extras.py.
"""
import json, math, os, threading, time, urllib.parse, urllib.request
from pathlib import Path

import extras, sources

NEW = 10 * 60  # Opening the page again within this many seconds fetches nothing.
LIMIT = 8 * 1024 * 1024
AGENT = "BillboardWeather/1.0 (personal weather page)"
PAGE = Path(__file__).with_name("page.html").read_bytes()
PLACES_FILE = Path(os.environ.get("PLACES", "/config/places.json"))

PLACES = []  # Filled by start().
WORDS = {0: "Clear", 1: "Mainly clear", 2: "Partly cloudy", 3: "Overcast", 45: "Fog", 48: "Fog",
         51: "Drizzle", 53: "Drizzle", 55: "Drizzle", 56: "Freezing drizzle", 57: "Freezing drizzle",
         61: "Light rain", 63: "Rain", 65: "Heavy rain", 66: "Freezing rain", 67: "Freezing rain",
         71: "Light snow", 73: "Snow", 75: "Heavy snow", 77: "Snow grains", 80: "Rain showers",
         81: "Rain showers", 82: "Heavy showers", 85: "Snow showers", 86: "Snow showers",
         95: "Thunderstorm", 96: "Thunderstorm, hail", 99: "Thunderstorm, hail"}
ZONES = {-28800: "PST", -25200: "PDT", -21600: "CST", -18000: "CDT"}


# Forecast -------------------------------------------------------------------------------------

def weather_url(place):
    return "https://api.open-meteo.com/v1/forecast?" + urllib.parse.urlencode({
        "latitude": place["latitude"], "longitude": place["longitude"], "elevation": place["elevation"],
        "hourly": "temperature_2m,precipitation_probability,precipitation,wind_gusts_10m",
        "daily": "weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max,"
                 "precipitation_sum,snowfall_sum,wind_gusts_10m_max,sunrise,sunset,cloud_cover_mean,wind_speed_10m_mean,dew_point_2m_mean",
        "temperature_unit": "fahrenheit", "wind_speed_unit": "mph", "precipitation_unit": "inch",
        "timezone": "auto", "timeformat": "unixtime", "forecast_days": 7, "forecast_hours": 24}, safe=",")


def columns(block, names, count):
    """Rows from Open-Meteo's parallel lists; an incomplete forecast is an error."""
    lists = [block[name] for name in names]
    if any(len(values) != count for values in lists):
        raise ValueError("incomplete forecast")
    return [list(row) for row in zip(*lists)]


def weather(text, regions, low_model=None):
    data = json.loads(text)
    if not isinstance(data, list) or len(data) != 1 + len(regions):
        raise ValueError("unexpected forecast")
    home = data[0]
    offset = int(home["utc_offset_seconds"])
    daily = ("time", "temperature_2m_max", "temperature_2m_min", "precipitation_probability_max",
             "precipitation_sum", "snowfall_sum", "wind_gusts_10m_max", "sunrise", "sunset", "weather_code",
             "cloud_cover_mean", "wind_speed_10m_mean", "dew_point_2m_mean")
    keys = ("time", "high", "low", "chance", "rain", "snow", "gusts", "sunrise", "sunset", "code", "cloud", "wind", "dew")
    days = [dict(zip(keys, row)) for row in columns(home["daily"], daily, 7)]
    for day in days:
        day["text"] = WORDS.get(day.pop("code"), "")
    result = {"offset": offset, "zone": ZONES.get(offset) or str(home.get("timezone_abbreviation", "")),
            "hours": columns(home["hourly"], ("time", "temperature_2m", "precipitation_probability",
                                              "precipitation", "wind_gusts_10m"), 24),
            "days": days,
            "regions": [{"name": name, "days": [dict(zip(keys[:7], row)) for row in columns(d["daily"], daily[:7], 7)]}
                        for name, d in zip(regions, data[1:])]}
    if low_model:
        extras.correct_lows(result, low_model)
    return result


def nws(text):
    events = []
    for feature in json.loads(text)["features"]:
        event = (feature.get("properties") or {}).get("event")
        if isinstance(event, str) and event not in events:
            events.append(event)
    return events


# Moon (John Walker's public-domain moontool) and meteor showers (IMO working list) --------------

MONTH = 29.53058868
PHASES = ["New moon", "First quarter", "Full moon", "Last quarter"]
SPANS = ["Waxing crescent", "Waxing gibbous", "Waning gibbous", "Waning crescent"]
SHOWERS = [("Quadrantids", 283.15, 80), ("Lyrids", 32.32, 18), ("Eta Aquariids", 45.5, 50),
           ("Delta Aquariids", 128, 25), ("Perseids", 140.0, 100), ("Orionids", 208, 20),
           ("Leonids", 235.27, 15), ("Geminids", 262.2, 150), ("Ursids", 270.7, 10)]


def true_phase(k, phase):
    def s(degrees):
        return math.sin(math.radians(degrees))

    def c(degrees):
        return math.cos(math.radians(degrees))
    k += phase
    t = k / 1236.85
    t2, t3 = t * t, t * t * t
    pt = (2415020.75933 + MONTH * k + 0.0001178 * t2 - 0.000000155 * t3
          + 0.00033 * s(166.56 + 132.87 * t - 0.009173 * t2))
    m = 359.2242 + 29.10535608 * k - 0.0000333 * t2 - 0.00000347 * t3
    mp = 306.0253 + 385.81691806 * k + 0.0107306 * t2 + 0.00001236 * t3
    f = 21.2964 + 390.67050646 * k - 0.0016528 * t2 - 0.00000239 * t3
    if phase < 0.01 or abs(phase - 0.5) < 0.01:
        return pt + ((0.1734 - 0.000393 * t) * s(m) + 0.0021 * s(2 * m) - 0.4068 * s(mp)
                     + 0.0161 * s(2 * mp) - 0.0004 * s(3 * mp) + 0.0104 * s(2 * f)
                     - 0.0051 * s(m + mp) - 0.0074 * s(m - mp) + 0.0004 * s(2 * f + m)
                     - 0.0004 * s(2 * f - m) - 0.0006 * s(2 * f + mp) + 0.0010 * s(2 * f - mp)
                     + 0.0005 * s(m + 2 * mp))
    pt += ((0.1721 - 0.0004 * t) * s(m) + 0.0021 * s(2 * m) - 0.6280 * s(mp)
           + 0.0089 * s(2 * mp) - 0.0004 * s(3 * mp) + 0.0079 * s(2 * f)
           - 0.0119 * s(m + mp) - 0.0047 * s(m - mp) + 0.0003 * s(2 * f + m)
           - 0.0004 * s(2 * f - m) - 0.0006 * s(2 * f + mp) + 0.0021 * s(2 * f - mp)
           + 0.0003 * s(m + 2 * mp) + 0.0004 * s(m - 2 * mp) - 0.0003 * s(2 * m + mp))
    w = 0.0028 - 0.0004 * c(m) + 0.0003 * c(mp)
    return pt + (w if phase < 0.5 else -w)


def moon(now):
    jd = now / 86400 + 2440587.5
    k = math.floor((jd - 2415020.75933) / MONTH) - 1
    previous, following = true_phase(k, 0), true_phase(k + 1, 0)
    while following <= jd:
        k += 1
        previous, following = following, true_phase(k + 1, 0)
    phase = (jd - previous) / (following - previous)
    events = [(true_phase(k + i // 4, i % 4 / 4), i % 4) for i in range(12)]
    name = SPANS[int(phase * 4) & 3]
    for when, quarter in events[:5]:
        if abs(when - jd) < 1:
            name = PHASES[quarter]
    return {"name": name, "age": jd - previous, "phase": phase,
            "lit": (1 - math.cos(2 * math.pi * phase)) / 2,
            "next": [{"name": PHASES[q], "time": round((when - 2440587.5) * 86400)}
                     for when, q in events if when > jd][:4]}


def sun_longitude(seconds):
    n = seconds / 86400 + 2440587.5 - 2451545
    g = math.radians(357.528 + 0.9856003 * n)
    return 280.460 + 0.9856474 * n + 1.915 * math.sin(g) + 0.020 * math.sin(2 * g) - 3.82394e-5 * n


def meteors(now, offset):
    today, best = math.floor((now + offset) / 86400), None
    for name, longitude, rate in SHOWERS:
        for year in (0, 1):
            peak = now + year * 31558150
            for _ in range(6):
                peak += math.remainder(longitude - sun_longitude(peak), 360) / 0.98564736 * 86400
            # A peak from noon to noon belongs to the night that starts on the first day.
            evening = math.floor((peak + offset - 43200) / 86400)
            if evening >= today and (best is None or peak < best["peak"]):
                best = {"name": name, "rate": rate, "peak": peak, "tonight": evening == today,
                        "evening": evening * 86400 + 43200 - offset}
    best["moon_lit"] = moon(best["evening"] + 43200)["lit"]
    return best


# Fetching and serving -------------------------------------------------------------------------

kept = {}  # (place number, "weather" | "status" | "alerts" | "extra") -> {"at": time, "data": ...}


def get(url):
    request = urllib.request.Request(url, headers={"User-Agent": AGENT, "Accept": "*/*"})
    with urllib.request.urlopen(request, timeout=25) as reply:
        content = reply.read(LIMIT + 1)
    if len(content) > LIMIT:
        raise ValueError("reply too large")
    return content.decode("utf-8", "replace")


def read_status(status):
    source = sources.load(status["kind"])
    if not hasattr(source, "parse"):
        raise ValueError(f"{status['kind']} works on the badge only")
    return source.parse(get(source.url(status["options"])), status["options"], time.time())


def refresh_place(number, place):
    """Failures keep the last good copy."""
    jobs = {"weather": lambda: weather(get(weather_url(place)), place["regions"], place.get("low_model")),
            "status": lambda: read_status(place["status"])}
    if place["alert_points"]:
        jobs["alerts"] = lambda: [nws(get("https://api.weather.gov/alerts/active?point=" + p))
                                  for p in place["alert_points"]]
    extra = place.get("extra") or {}
    if extra.get("kind") in extras.KINDS:
        jobs["extra"] = lambda: extras.KINDS[extra["kind"]](get, extra, time.time())
    for what, job in jobs.items():
        try:
            kept[number, what] = {"at": int(time.time()), "data": job()}
        except Exception as error:
            print(f"website: {place['name']} {what}: {type(error).__name__}: {error}", flush=True)


def refresh():
    """All the places at once, in the background. The page asks again until it's done."""
    try:
        threads = [threading.Thread(target=refresh_place, args=item, daemon=True) for item in enumerate(PLACES)]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
    finally:
        fetching.release()


fetching, tried = threading.Lock(), 0


def update():
    """Starts a fetch if the last one is old. True while one is running."""
    global tried
    if time.time() - tried >= NEW and fetching.acquire(blocking=False):
        tried = time.time()
        try:
            threading.Thread(target=refresh, daemon=True).start()
        except RuntimeError:  # No more threads: the next visit tries again.
            tried = 0
            fetching.release()
    return fetching.locked()


def snapshot():
    updating, now = update(), time.time()
    home = kept.get((0, "weather"))
    places = [{**{k: place[k] for k in ("name", "detail", "heat", "gust")},
               "status_label": place["status"]["label"], "phone": place["status"]["phone"],
               "has_alerts": bool(place["alert_points"]), "adjusted": bool(place.get("low_model")),
               "extra_kind": (place.get("extra") or {}).get("kind"), "extra_name": (place.get("extra") or {}).get("name", ""),
               **{what: kept.get((number, what)) for what in ("weather", "status", "alerts", "extra")}}
              for number, place in enumerate(PLACES)]
    offset = home["data"]["offset"] if home else -28800
    return {"now": int(now), "updating": updating, "offset": offset, "zone": ZONES.get(offset, ""), "places": places,
            "moon": moon(now), "meteors": meteors(now, offset)}


def start():
    if not PLACES_FILE.is_file():
        raise FileNotFoundError(f"no {PLACES_FILE.name}; copy it into the config folder next to compose.yaml")
    PLACES[:] = json.loads(PLACES_FILE.read_text())
    if not PLACES:
        raise ValueError(f"{PLACES_FILE.name} has no places")
    for place in PLACES:
        sources.load(place["status"]["kind"])
