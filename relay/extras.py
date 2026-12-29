"""A place's extra on the weather page: the tides or a lake. Mirrors firmware/extras; change both together.

Each kind has a function that downloads and returns what page.html draws. The moon needs none: the page
always shows it.
"""
import csv, json, time, urllib.parse
from datetime import datetime, timezone

DAYS = 7


def utc(text):
    return int(datetime.fromisoformat(text.replace("Z", "")).replace(tzinfo=timezone.utc).timestamp())


def tides(get, options, now):
    reply = json.loads(get("https://api.tidesandcurrents.noaa.gov/api/prod/datagetter?" + urllib.parse.urlencode({
        "product": "predictions", "interval": "hilo", "datum": "MLLW", "units": "english", "time_zone": "gmt",
        "format": "json", "station": options["station"], "range": 72,
        "begin_date": time.strftime("%Y%m%d", time.gmtime(now))})))
    # All three days, so that a kept copy still has the next tides in it.
    return {"tides": [{"time": utc(t["t"]), "feet": float(t["v"]), "high": t["type"] == "H"} for t in reply["predictions"]]}


def noaa_lake(get, dataset, name, options, now, low, high):
    """Today's value from NOAA's lake analysis: {"time", "value"}. An error if it's old or can't be right."""
    heading, _, row = list(csv.reader(get(f"https://apps.glerl.noaa.gov/erddap/griddap/{dataset}.csv?{name}%5B(last)%5D"
                                          f"%5B({options['latitude']})%5D%5B({options['longitude']})%5D").splitlines()))[:3]
    at, value = utc(row[0]), float(row[3])
    if heading[3] != name or now - at > 10 * 86400 or not low <= value <= high:
        raise ValueError(f"unexpected {name}")
    return {"time": at, "value": value}


def lake(get, options, now):
    def waves():
        daily = json.loads(get("https://marine-api.open-meteo.com/v1/marine?" + urllib.parse.urlencode({
            "latitude": options["latitude"], "longitude": options["longitude"], "daily": "wave_height_max",
            "length_unit": "imperial", "timezone": "auto", "timeformat": "unixtime", "forecast_days": DAYS})))["daily"]
        if len(daily["time"]) != DAYS or len(daily["wave_height_max"]) != DAYS:
            raise ValueError("incomplete waves")
        return [{"time": t, "feet": f} for t, f in zip(daily["time"], daily["wave_height_max"])]
    jobs = {"waves": waves,
            "water": lambda: noaa_lake(get, "GLSEA_ACSPO_GCS", "sst", options, now, -3, 40),
            "ice": lambda: noaa_lake(get, "GL_Ice_Concentration_GCS", "ice_concentration", options, now, 0, 101)}
    result, problems = {}, []
    for part, job in jobs.items():
        try:
            result[part] = job()
        except Exception as error:
            result[part] = None
            problems.append(f"{part}: {error}")
    if len(problems) == len(jobs):
        raise ValueError("; ".join(problems))
    return result


KINDS = {"tides": tides, "lake": lake}


def correct_lows(data, model):
    """The same correction as correct_lows() in firmware/main/weather.c, on what website.weather() returns."""
    base, share, cloud, wind, dew, up_to = model
    days, forecast, off = data["days"], [], []
    for d in days:
        low, change = d["low"], 0.0
        if None not in (low, d["cloud"], d["wind"], d["dew"]) and low <= up_to:
            change = min(max(low - (base + share * low + cloud * d["cloud"] + wind * d["wind"] + dew * d["dew"]), 0), 15)
        forecast.append(low)
        off.append(change)
        if low is not None:
            d["low"] = low - change
    for hour in data["hours"]:
        d = max([i for i, day in enumerate(days) if day["time"] <= hour[0]], default=0)
        t, high, low = hour[1], days[d]["high"], forecast[d]
        if None in (t, high, low) or high - low < 1:
            continue
        nights = ((hour[0] - days[d]["time"]) / 3600 - 6) / 24  # Since this day's coldest hour, about 6 am.
        other, change = d + (-1 if nights < 0 else 1), off[d]
        if 0 <= other < len(days):
            change += (off[other] - off[d]) * abs(nights)
        hour[1] = max(t - change * min(max((high - t) / (high - low), 0), 1), min(t, days[d]["low"]))
