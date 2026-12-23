"""Weather from Open-Meteo (no key needed)."""

from __future__ import annotations

from datetime import date
from typing import Any, Callable

from ..util import http_json

URL = (
    "https://api.open-meteo.com/v1/forecast?latitude={lat:.4f}&longitude={lon:.4f}"
    "&current=temperature_2m,apparent_temperature,weather_code,wind_speed_10m,is_day,precipitation"
    "&hourly=temperature_2m,precipitation_probability,weather_code&forecast_hours=6"
    "&daily=sunrise,sunset,temperature_2m_max,temperature_2m_min,weather_code,precipitation_probability_max"
    "&forecast_days=4&timezone=auto"
)
DAY_NAMES = ("Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun")

# WMO weather codes -> (label, icon key the bar draws)
CODES: dict[int, tuple[str, str]] = {
    0: ("Clear", "clear"), 1: ("Mostly clear", "clear"), 2: ("Partly cloudy", "partly"),
    3: ("Cloudy", "cloud"), 45: ("Fog", "fog"), 48: ("Icy fog", "fog"),
    51: ("Light drizzle", "drizzle"), 53: ("Drizzle", "drizzle"), 55: ("Heavy drizzle", "drizzle"),
    56: ("Freezing drizzle", "drizzle"), 57: ("Freezing drizzle", "drizzle"),
    61: ("Light rain", "rain"), 63: ("Rain", "rain"), 65: ("Heavy rain", "rain"),
    66: ("Freezing rain", "rain"), 67: ("Freezing rain", "rain"),
    71: ("Light snow", "snow"), 73: ("Snow", "snow"), 75: ("Heavy snow", "snow"), 77: ("Snow grains", "snow"),
    80: ("Showers", "showers"), 81: ("Showers", "showers"), 82: ("Heavy showers", "showers"),
    85: ("Snow showers", "snow"), 86: ("Snow showers", "snow"),
    95: ("Thunderstorm", "storm"), 96: ("Storm, hail", "storm"), 99: ("Storm, hail", "storm"),
}


def describe(code: int | None) -> tuple[str, str]:
    if code is None:
        return ("Unknown", "cloud")
    return CODES.get(int(code), ("Unknown", "cloud"))


def parse(payload: dict[str, Any]) -> dict[str, Any]:
    cur = payload.get("current") or {}
    label, icon = describe(cur.get("weather_code"))
    hourly = payload.get("hourly") or {}
    hours = []
    for i, t in enumerate(hourly.get("time") or []):
        h_label, h_icon = describe((hourly.get("weather_code") or [None])[i])
        hours.append({
            "time": t[-5:],
            "temp": round((hourly.get("temperature_2m") or [0])[i]),
            "rain_pct": (hourly.get("precipitation_probability") or [None])[i],
            "icon": h_icon,
        })
    daily = payload.get("daily") or {}

    def first(key: str) -> Any:
        vals = daily.get(key) or []
        return vals[0] if vals else None

    rain_next = max((h["rain_pct"] or 0) for h in hours[:3]) if hours else None

    # the next three days (index 0 is today, already in high/low)
    days = []
    dates = daily.get("time") or []
    for i in range(1, min(4, len(dates))):
        def at(key: str) -> Any:
            vals = daily.get(key) or []
            return vals[i] if i < len(vals) else None
        try:
            name = DAY_NAMES[date.fromisoformat(dates[i]).weekday()]
        except (TypeError, ValueError):
            continue
        d_label, d_icon = describe(at("weather_code"))
        hi, lo, rain = at("temperature_2m_max"), at("temperature_2m_min"), at("precipitation_probability_max")
        days.append({
            "day": name,
            "date": dates[i],
            "label": d_label,
            "icon": d_icon,
            "high": round(hi) if hi is not None else None,
            "low": round(lo) if lo is not None else None,
            "rain_pct": round(rain) if rain is not None else None,
        })
    return {
        "temp": round(cur["temperature_2m"]) if "temperature_2m" in cur else None,
        "feels": round(cur["apparent_temperature"]) if "apparent_temperature" in cur else None,
        "label": label,
        "icon": icon,
        "is_day": bool(cur.get("is_day", 1)),
        "wind_kmh": round(cur["wind_speed_10m"]) if "wind_speed_10m" in cur else None,
        "high": round(first("temperature_2m_max")) if first("temperature_2m_max") is not None else None,
        "low": round(first("temperature_2m_min")) if first("temperature_2m_min") is not None else None,
        "sunrise": (first("sunrise") or "")[-5:] or None,
        "sunset": (first("sunset") or "")[-5:] or None,
        "rain_next_3h": rain_next,
        "hours": hours,
        "days": days,
    }


class Weather:
    def __init__(self, lat: float, lon: float, get_json: Callable[[str], Any] = http_json):
        self.lat, self.lon = lat, lon
        self.get_json = get_json

    def refresh(self) -> tuple[dict[str, Any], float]:
        return parse(self.get_json(URL.format(lat=self.lat, lon=self.lon))), 600
