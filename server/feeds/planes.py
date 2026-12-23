"""Planes overhead from adsb.fi (adsb.lol if adsb.fi is down), with routes
from adsbdb.com.

adsb.fi allows one request a second for personal, non-commercial use and asks
to be credited with a link; adsb.lol allows 500 requests a day. When either
says "too many requests" it's left alone for as long as it asks.
"""

from __future__ import annotations

import math
import time
from typing import Any, Callable

from ..util import FetchError, http_json

# Both answer in the ADSBexchange v2 format: {"ac": [...]} with dst/dir from the point.
SOURCES = [
    ("adsb.fi", "https://opendata.adsb.fi/api/v3/lat/{lat:.4f}/lon/{lon:.4f}/dist/{radius}", "https://adsb.fi"),
    ("adsb.lol", "https://api.adsb.lol/v2/point/{lat:.4f}/{lon:.4f}/{radius}", "https://adsb.lol"),
]
NEAR_AIRPORT_NM = 30  # airports this close to you are learned from routes
LOW_FT = 7000         # below this, a climbing/descending plane near an airport is leaving/landing there
FROM_AIRPORT_NM = 12
EVERY_S = 20          # adsb.fi: 4,320 requests a day, well under its one a second
REST_S = 600          # a source that says 429 without saying for how long
REST_MAX_S = 6 * 3600
ROUTE_URL = "https://api.adsbdb.com/v0/callsign/{callsign}"

# Friendly names for common ICAO type codes seen around Irish and UK skies.
TYPES = {
    "A19N": "A319neo", "A20N": "A320neo", "A21N": "A321neo", "A319": "A319", "A320": "A320",
    "A321": "A321", "A332": "A330-200", "A333": "A330-300", "A339": "A330-900", "A359": "A350-900",
    "A35K": "A350-1000", "A388": "A380", "A306": "A300", "AT75": "ATR 72", "AT76": "ATR 72-600",
    "B38M": "737 MAX 8", "B39M": "737 MAX 9", "B737": "737-700", "B738": "737-800", "B739": "737-900",
    "B744": "747-400", "B748": "747-8", "B752": "757-200", "B763": "767-300", "B772": "777-200",
    "B77W": "777-300ER", "B788": "787-8", "B789": "787-9", "B78X": "787-10", "BCS1": "A220-100",
    "BCS3": "A220-300", "CRJ9": "CRJ-900", "DH8D": "Dash 8-400", "E190": "E190", "E195": "E195",
    "E290": "E190-E2", "E295": "E195-E2", "C172": "Cessna 172", "EC35": "EC135 heli",
    "EC45": "H145 heli", "AW39": "AW139 heli", "S92": "S-92 heli", "PC12": "Pilatus PC-12",
    "C25A": "Citation CJ2", "C56X": "Citation Excel", "GLF6": "Gulfstream G650", "BE20": "King Air",
}

AIRLINES = {
    "EIN": "Aer Lingus", "RYR": "Ryanair", "EAI": "Emerald", "STK": "Stobart", "BAW": "British Airways",
    "EZY": "easyJet", "EJU": "easyJet", "DLH": "Lufthansa", "AFR": "Air France", "KLM": "KLM",
    "UAL": "United", "AAL": "American", "DAL": "Delta", "UAE": "Emirates", "QTR": "Qatar",
    "ETD": "Etihad", "THY": "Turkish", "SAS": "SAS", "IBE": "Iberia", "VLG": "Vueling",
    "TVF": "Transavia", "TRA": "Transavia", "WZZ": "Wizz Air", "LOG": "Loganair", "ACA": "Air Canada",
    "JBU": "JetBlue", "ICE": "Icelandair", "FIN": "Finnair", "SWR": "Swiss", "AUA": "Austrian",
    "TAP": "TAP", "BEL": "Brussels", "AEA": "Air Europa", "ETH": "Ethiopian", "CFE": "BA CityFlyer",
    "IRL": "Irish Air Corps", "RCH": "US Air Force", "ASL": "ASL Airlines", "FDX": "FedEx", "UPS": "UPS",
}


def _alt(a: dict[str, Any]) -> int | None:
    alt = a.get("alt_baro")
    if alt == "ground":
        return 0
    try:
        return int(alt)
    except (TypeError, ValueError):
        return None


def parse_aircraft(a: dict[str, Any]) -> dict[str, Any] | None:
    """Turn one adsb.lol record into a plane, or None for ground clutter."""
    callsign = (a.get("flight") or "").strip().strip("@")
    if callsign and set(callsign) <= {"0"}:
        callsign = ""
    alt = _alt(a)
    reg = a.get("r") or ""
    typ = a.get("t") or ""
    if typ == "TWR" or reg in ("TWR", "GND"):
        return None  # airport ground transmitters
    on_ground = alt == 0
    if on_ground and not callsign:
        return None  # vehicles and parked aircraft
    prefix = callsign[:3] if len(callsign) >= 4 and callsign[:3].isalpha() else ""
    return {
        "hex": a.get("hex"),
        "callsign": callsign or None,
        "reg": reg or None,
        "type": typ or None,
        "type_name": TYPES.get(typ, typ or None),
        "airline": AIRLINES.get(prefix),
        "alt_ft": alt,
        "on_ground": on_ground,
        "speed_kt": round(a["gs"]) if isinstance(a.get("gs"), (int, float)) else None,
        "track": round(a["track"]) if isinstance(a.get("track"), (int, float)) else None,
        "climb_fpm": a.get("baro_rate") if isinstance(a.get("baro_rate"), int) else None,
        "dist_nm": round(float(a.get("dst") or 0), 1),
        "bearing": round(float(a.get("dir") or 0)),
        "lat": a.get("lat"),
        "lon": a.get("lon"),
    }


def _minutes(secs: float) -> str:
    m = max(1, round(secs / 60))
    return f"{m} min" if m < 90 else f"{round(m / 60)} h"


def compass(deg: float | None) -> str | None:
    if deg is None:
        return None
    names = ["N", "NE", "E", "SE", "S", "SW", "W", "NW"]
    return names[int(((deg % 360) + 22.5) // 45) % 8]


def parse_route(payload: dict[str, Any]) -> dict[str, Any] | None:
    fr = ((payload or {}).get("response") or {})
    if not isinstance(fr, dict):
        return None
    fr = fr.get("flightroute")
    if not fr:
        return None
    o, d = fr.get("origin") or {}, fr.get("destination") or {}
    return {
        "flight": fr.get("callsign_iata") or fr.get("callsign"),
        "airline": (fr.get("airline") or {}).get("name"),
        "from": o.get("iata_code"),
        "from_city": o.get("municipality"),
        "from_pos": (o.get("latitude"), o.get("longitude")),
        "to": d.get("iata_code"),
        "to_city": d.get("municipality"),
        "to_pos": (d.get("latitude"), d.get("longitude")),
    }


def distance_nm(a: tuple[float, float], b: tuple[float, float]) -> float:
    """Great-circle distance in nautical miles."""
    lat1, lon1, lat2, lon2 = map(math.radians, (a[0], a[1], b[0], b[1]))
    h = math.sin((lat2 - lat1) / 2) ** 2 + math.cos(lat1) * math.cos(lat2) * math.sin((lon2 - lon1) / 2) ** 2
    return 2 * 3440.065 * math.asin(min(1.0, math.sqrt(h)))


def bearing_deg(a: tuple[float, float], b: tuple[float, float]) -> float:
    """Initial compass bearing from a to b."""
    lat1, lon1, lat2, lon2 = map(math.radians, (a[0], a[1], b[0], b[1]))
    y = math.sin(lon2 - lon1) * math.cos(lat2)
    x = math.cos(lat1) * math.sin(lat2) - math.sin(lat1) * math.cos(lat2) * math.cos(lon2 - lon1)
    return math.degrees(math.atan2(y, x)) % 360


def route_fits(route: dict[str, Any], lat: float | None, lon: float | None,
               alt_ft: int | None = None) -> bool:
    """Callsigns get reused, so route databases go stale. Keep a route only if
    the plane is roughly on the way between its origin and destination, and
    a low plane (taking off or landing) is near one of those two airports."""
    if lat is None or lon is None:
        return True
    try:
        o = (float(route["from_pos"][0]), float(route["from_pos"][1]))
        d = (float(route["to_pos"][0]), float(route["to_pos"][1]))
    except (KeyError, TypeError, ValueError, IndexError):
        return True  # no coordinates to judge by
    here = (float(lat), float(lon))
    to_origin, to_dest = distance_nm(o, here), distance_nm(here, d)
    if alt_ft is not None and alt_ft < 6000 and min(to_origin, to_dest) > 40:
        return False
    return to_origin + to_dest <= distance_nm(o, d) * 1.2 + 60


class Planes:
    def __init__(self, cfg: dict[str, Any], lat: float, lon: float,
                 get_json: Callable[[str], Any] = http_json):
        self.cfg = cfg
        self.lat, self.lon = lat, lon
        self.get_json = get_json
        self.clock = time.time
        self._routes: dict[str, tuple[float, dict[str, Any] | None]] = {}
        self._resting: dict[str, float] = {}  # source name -> time it may be asked again
        self.airports: dict[str, tuple[str, float, float]] = {}  # learned: IATA -> (city, lat, lon)

    def _learn(self, info: dict[str, Any]) -> None:
        """Remember airports near you from any route's endpoints (their
        coordinates are right even when the route itself is stale)."""
        for side in ("from", "to"):
            code, pos = info.get(side), info.get(side + "_pos") or (None, None)
            try:
                lat, lon = float(pos[0]), float(pos[1])
            except (TypeError, ValueError, IndexError):
                continue
            if code and code not in self.airports and distance_nm((self.lat, self.lon), (lat, lon)) <= NEAR_AIRPORT_NM:
                self.airports[code] = (info.get(side + "_city") or code, lat, lon)

    def guess_route(self, p: dict[str, Any]) -> dict[str, Any] | None:
        """For a plane with no usable route: low, near a known airport and
        climbing means it just left it; descending means it's about to land."""
        climb, alt, track = p.get("climb_fpm"), p.get("alt_ft"), p.get("track")
        if p.get("lat") is None or p.get("lon") is None or alt is None or alt > LOW_FT:
            return None
        here = (float(p["lat"]), float(p["lon"]))
        best = min(self.airports.items(), key=lambda kv: distance_nm(here, kv[1][1:]), default=None)
        if not best:
            return None
        code, (city, alat, alon) = best
        dist = distance_nm(here, (alat, alon))
        if dist > FROM_AIRPORT_NM:
            return None
        if climb is not None and climb > 300:
            leaving = True
        elif climb is not None and climb < -300:
            leaving = False
        elif track is not None and alt < 3500 and dist < 8:
            # level (a flare, or levelled off after take-off): which way is it pointing?
            off = abs((bearing_deg(here, (alat, alon)) - float(track) + 180) % 360 - 180)
            leaving = off > 90
        else:
            return None
        side = "from" if leaving else "to"
        other = "to" if side == "from" else "from"
        return {"flight": None, "airline": p.get("airline"), side: code, side + "_city": city,
                other: None, other + "_city": None, "guess": "leaving" if side == "from" else "landing"}

    def _fetch_point(self, radius: int) -> tuple[dict[str, Any], str, str]:
        """The first source that answers, as (payload, name, home page)."""
        now, errors = self.clock(), []
        for name, url, home in SOURCES:
            until = self._resting.get(name, 0)
            if until > now:
                errors.append(f"{name} asked for a break ({_minutes(until - now)})")
                continue
            try:
                payload = self.get_json(url.format(lat=self.lat, lon=self.lon, radius=radius))
            except FetchError as e:
                if e.status == 429:
                    wait = min(REST_MAX_S, e.retry_after if e.retry_after is not None else REST_S)
                    self._resting[name] = now + max(wait, 30)
                    errors.append(f"{name} asked for a break ({_minutes(wait)})")
                else:
                    errors.append(str(e))
                continue
            if not isinstance(payload, dict):
                errors.append(f"odd answer from {name}")
                continue
            self._resting.pop(name, None)
            return payload, name, home
        raise FetchError("; ".join(errors) or "no plane data")

    def route(self, callsign: str) -> dict[str, Any] | None:
        hit = self._routes.get(callsign)
        if hit and time.time() - hit[0] < 6 * 3600:
            return hit[1]
        try:
            info = parse_route(self.get_json(ROUTE_URL.format(callsign=callsign)))
        except FetchError:
            info = None  # unknown callsigns are 404s; remember that too
        if info:
            self._learn(info)
        self._routes[callsign] = (time.time(), info)
        if len(self._routes) > 500:
            for k in sorted(self._routes, key=lambda k: self._routes[k][0])[:100]:
                del self._routes[k]
        return info

    def refresh(self) -> tuple[dict[str, Any], float]:
        radius = int(self.cfg.get("radius_nm", 15))
        payload, source, home = self._fetch_point(radius)
        planes = [p for p in (parse_aircraft(a) for a in payload.get("ac") or []) if p]
        airborne = sorted((p for p in planes if not p["on_ground"]), key=lambda p: p["dist_nm"])
        top, want_routes = airborne[:3], self.cfg.get("routes", True)
        # look every route up first: each one can teach us where the local airports are
        found = {id(p): self.route(p["callsign"]) for p in top if want_routes and p["callsign"]}
        for p in top:
            p["from_dir"] = compass(p["bearing"])
            if not want_routes:
                continue
            route = found.get(id(p))
            if route and route_fits(route, p["lat"], p["lon"], p["alt_ft"]):
                p["route"] = {k: v for k, v in route.items() if not k.endswith("_pos")}
            else:
                p["route"] = self.guess_route(p)  # stale, unknown or no callsign
        data = {
            "radius_nm": radius,
            "count": len(airborne),
            "on_ground": sum(1 for p in planes if p["on_ground"]),
            "nearest": airborne[0] if airborne else None,
            "list": airborne[:6],
            "source": source,      # credit it on screen (adsb.fi's terms)
            "source_url": home,
        }
        return data, EVERY_S
