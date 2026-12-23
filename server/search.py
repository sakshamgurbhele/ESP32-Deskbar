"""Look-ups for the settings page: find a team (ESPN) or a place (Open-Meteo)."""

from __future__ import annotations

import threading
import time
from typing import Any, Callable
from urllib.parse import quote

from .feeds.football import LEAGUE_NAMES, SEARCH_URL, _is_womens_or_youth
from .util import http_json

COUNTRIES = {
    "eng": "England", "sco": "Scotland", "wal": "Wales", "nir": "Northern Ireland", "irl": "Ireland",
    "esp": "Spain", "ger": "Germany", "ita": "Italy", "fra": "France", "por": "Portugal", "ned": "Netherlands",
    "bel": "Belgium", "tur": "Turkey", "usa": "USA", "mex": "Mexico", "bra": "Brazil", "arg": "Argentina",
    "ksa": "Saudi Arabia", "jpn": "Japan", "aus": "Australia", "uefa": "Europe", "fifa": "International",
}


def league_label(slug: str) -> str:
    """'eng.1' -> 'Premier League', 'eng.fa_qual' -> 'England', 'xyz.2' -> 'xyz.2'."""
    if slug in LEAGUE_NAMES:
        return LEAGUE_NAMES[slug]
    country = COUNTRIES.get(slug.split(".")[0])
    if not country:
        return slug
    level = slug.split(".")[1] if "." in slug else ""
    return f"{country} · tier {level}" if level.isdigit() and level != "1" else country


PLACES_URL = "https://geocoding-api.open-meteo.com/v1/search?name={q}&count=8&language=en&format=json"


class Search:
    def __init__(self, get_json: Callable[[str], Any] = http_json, ttl: float = 600):
        self.get_json = get_json
        self.ttl = ttl
        self._cache: dict[str, tuple[float, list[dict[str, Any]]]] = {}
        self._lock = threading.Lock()

    def _cached(self, key: str, fn: Callable[[], list[dict[str, Any]]]) -> list[dict[str, Any]]:
        now = time.time()
        with self._lock:
            hit = self._cache.get(key)
            if hit and now - hit[0] < self.ttl:
                return hit[1]
        result = fn()
        with self._lock:
            if len(self._cache) > 200:
                self._cache.clear()
            self._cache[key] = (now, result)
        return result

    @staticmethod
    def _clean(q: str) -> str:
        return " ".join(q.split())[:60]

    def teams(self, q: str) -> list[dict[str, Any]]:
        q = self._clean(q)
        if len(q) < 2:
            return []

        def run() -> list[dict[str, Any]]:
            payload = self.get_json(SEARCH_URL.format(q=quote(q)))
            wants_other = any(w in q.lower() for w in ("women", "u21", "u23", "youth"))
            out: list[dict[str, Any]] = []
            for item in payload.get("items") or []:
                if item.get("sport") != "soccer" or item.get("type", "team") != "team":
                    continue
                slug = str(item.get("defaultLeagueSlug") or item.get("league") or "")
                name = str(item.get("displayName") or "")
                if not wants_other and _is_womens_or_youth(slug, name):
                    continue
                logo = next((lg.get("href") for lg in item.get("logos") or []
                             if "default" in (lg.get("rel") or [])), None)
                out.append({"id": str(item["id"]), "name": name, "league": slug,
                            "league_name": league_label(slug), "abbr": item.get("abbreviation") or "",
                            "logo": logo})
            return out[:8]

        return self._cached("t:" + q.lower(), run)

    def places(self, q: str) -> list[dict[str, Any]]:
        q = self._clean(q)
        if len(q) < 2:
            return []

        def run() -> list[dict[str, Any]]:
            payload = self.get_json(PLACES_URL.format(q=quote(q)))
            out = []
            for r in payload.get("results") or []:
                if r.get("latitude") is None or r.get("longitude") is None:
                    continue
                where = ", ".join(x for x in (r.get("admin1"), r.get("country")) if x)
                out.append({"name": r.get("name", ""), "where": where,
                            "lat": round(float(r["latitude"]), 4), "lon": round(float(r["longitude"]), 4),
                            "timezone": r.get("timezone") or ""})
            return out

        return self._cached("p:" + q.lower(), run)
