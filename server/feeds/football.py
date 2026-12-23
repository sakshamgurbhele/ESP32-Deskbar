"""Football scores from ESPN's public site API.

Follows one team (live match, next fixture, last result) and lists what else
is on today in a few leagues. Detects goals between refreshes so the bar can
flash and the speaker can chime.
"""

from __future__ import annotations

import unicodedata
from datetime import datetime, timedelta, timezone
from typing import Any, Callable
from urllib.parse import quote
from zoneinfo import ZoneInfo

from ..util import FetchError, http_json, iso, parse_iso

BASE = "https://site.api.espn.com/apis/site/v2/sports/soccer"

LEAGUE_NAMES = {
    "eng.1": "Premier League",
    "esp.1": "LaLiga",
    "ger.1": "Bundesliga",
    "ita.1": "Serie A",
    "fra.1": "Ligue 1",
    "irl.1": "League of Ireland",
    "uefa.champions": "Champions League",
    "uefa.europa": "Europa League",
    "eng.fa": "FA Cup",
    "fifa.world": "World Cup",
}


def _score(val: Any) -> int | None:
    if val is None:
        return None
    if isinstance(val, dict):
        val = val.get("displayValue", val.get("value"))
    try:
        return int(float(val))
    except (TypeError, ValueError):
        return None


def parse_event(event: dict[str, Any], league: str | None = None) -> dict[str, Any]:
    """Flatten one ESPN event into the shape the bar draws."""
    comp = (event.get("competitions") or [{}])[0]
    status = comp.get("status") or event.get("status") or {}
    stype = status.get("type") or {}
    teams: dict[str, dict[str, Any]] = {}
    for c in comp.get("competitors") or []:
        t = c.get("team") or {}
        logo = t.get("logo") or ((t.get("logos") or [{}])[0].get("href"))
        teams[c.get("homeAway", "home")] = {
            "id": str(t.get("id", "")),
            "name": t.get("shortDisplayName") or t.get("displayName"),
            "abbr": t.get("abbreviation"),
            "color": ("#" + t["color"]) if t.get("color") else None,
            "logo": logo,
            "score": _score(c.get("score")),
            "winner": c.get("winner"),
        }
    goals = []
    for d in comp.get("details") or []:
        if not d.get("scoringPlay"):
            continue
        who = (d.get("athletesInvolved") or [{}])[0]
        goals.append({
            "team_id": str((d.get("team") or {}).get("id", "")),
            "minute": (d.get("clock") or {}).get("displayValue"),
            "player": who.get("shortName") or who.get("displayName"),
            "own_goal": bool(d.get("ownGoal")),
            "penalty": bool(d.get("penaltyKick")),
        })
    lg = event.get("league") or {}
    league = league or lg.get("slug")
    return {
        "id": str(event.get("id", "")),
        "league": league,
        "league_name": LEAGUE_NAMES.get(league or "", lg.get("abbreviation") or league),
        "start": iso(parse_iso(event.get("date"))),
        "state": stype.get("state", "pre"),          # pre | in | post
        "detail": stype.get("shortDetail") or stype.get("detail"),
        "clock": status.get("displayClock"),
        "home": teams.get("home"),
        "away": teams.get("away"),
        "goals": goals,
    }


def involves(match: dict[str, Any], team_id: str) -> bool:
    return any((match.get(side) or {}).get("id") == team_id for side in ("home", "away"))


SEARCH_URL = "https://site.web.api.espn.com/apis/common/v3/search?query={q}&type=team&limit=10"
STANDINGS_URL = "https://site.api.espn.com/apis/v2/sports/soccer/{league}/standings"


def _int(v: Any) -> int | None:
    try:
        return int(float(str(v).replace("+", "")))
    except (TypeError, ValueError):
        return None


def parse_standings(payload: dict[str, Any], team_id: str, rows: int = 5) -> dict[str, Any] | None:
    """Your team's league table, cut to `rows` rows around it (or the top
    when your team isn't in it). Cup competitions with groups have several
    tables; the one with your team in it is used."""
    tables = []
    for node in [payload] + list((payload or {}).get("children") or []):
        st = node.get("standings") if isinstance(node, dict) else None
        if isinstance(st, dict) and st.get("entries"):
            tables.append((node.get("name") or "", st))
    if not tables:
        return None
    name, st = next(((n, t) for n, t in tables
                     if any(str((e.get("team") or {}).get("id")) == team_id for e in t["entries"])), tables[0])
    out = []
    for e in st["entries"]:
        team = e.get("team") or {}
        stats = {x.get("name"): x.get("value", x.get("displayValue")) for x in e.get("stats") or [] if isinstance(x, dict)}
        out.append({"rank": _int(stats.get("rank")), "id": str(team.get("id") or ""),
                    "abbr": team.get("abbreviation") or (team.get("displayName") or "?")[:3].upper(),
                    "name": team.get("shortDisplayName") or team.get("displayName"),
                    "played": _int(stats.get("gamesPlayed")), "points": _int(stats.get("points")),
                    "gd": _int(stats.get("pointDifferential")), "mine": str(team.get("id")) == team_id})
    out.sort(key=lambda r: (r["rank"] is None, r["rank"] or 0))
    for i, r in enumerate(out):
        if r["rank"] is None:
            r["rank"] = i + 1
    at = next((i for i, r in enumerate(out) if r["mine"]), 0)
    start = max(0, min(at - rows // 2, len(out) - rows))
    return {"name": st.get("seasonDisplayName") or name, "size": len(out),
            "rank": out[at]["rank"] if out and out[at]["mine"] else None,
            "rows": out[start:start + rows]}


def _norm(s: str) -> list[str]:
    """'Brighton & Hove Albion FC' -> ['brighton', 'and', 'hove', 'albion']"""
    s = unicodedata.normalize("NFKD", s).encode("ascii", "ignore").decode().lower().replace("&", " and ")
    words = "".join(ch if ch.isalnum() else " " for ch in s).split()
    return [w for w in words if w not in ("fc", "cf", "afc", "sc")]


def name_score(query: str, candidate: str) -> int:
    """3 = same name, 2 = every word is a prefix of a word in order ('man united'
    ~ 'manchester united'), 1 = substring, 0 = no match."""
    q, c = _norm(query), _norm(candidate)
    if not q or not c:
        return 0
    if q == c:
        return 3
    i = 0
    for word in c:
        if i < len(q) and word.startswith(q[i]):
            i += 1
    if i == len(q):
        return 2
    return 1 if " ".join(q) in " ".join(c) else 0


def _is_womens_or_youth(slug: str, name: str) -> bool:
    slug = slug.lower()
    return (".w." in slug or slug.endswith(".w") or "wworld" in slug or "women" in slug
            or any(tag in name for tag in (" U17", " U19", " U20", " U21", " U23", " II", " B", " Castilla")))


def pick_search_result(payload: dict[str, Any], query: str, league: str = "") -> dict[str, str] | None:
    """Choose a team from ESPN's search: soccer only, senior men's sides unless
    the query asks otherwise, the configured league first, then ESPN's order."""
    wants_other = any(w in query.lower() for w in ("women", " w", "u21", "u23", "youth"))
    best: tuple[tuple[int, int, int], dict[str, str]] | None = None
    for rank, item in enumerate(payload.get("items") or []):
        if item.get("sport") != "soccer" or item.get("type", "team") != "team":
            continue
        slug = str(item.get("defaultLeagueSlug") or item.get("league") or "")
        name = str(item.get("displayName") or "")
        if not wants_other and _is_womens_or_youth(slug, name):
            continue
        key = (1 if league and slug == league else 0, -rank, 0)
        if best is None or key > best[0]:
            best = (key, {"id": str(item["id"]), "name": name, "league": slug})
    return best[1] if best else None


def find_team(teams_payload: dict[str, Any], name: str) -> dict[str, str] | None:
    """Match a club name against ESPN's teams list for one league."""
    best: tuple[int, dict[str, str]] | None = None
    for sport in teams_payload.get("sports") or []:
        for lg in sport.get("leagues") or []:
            for item in lg.get("teams") or []:
                t = item.get("team") or {}
                score = max(name_score(name, str(t.get(k) or "")) for k in
                            ("displayName", "shortDisplayName", "name", "nickname", "abbreviation", "location"))
                if score and (best is None or score > best[0]):
                    best = (score, {"id": str(t["id"]), "name": t.get("displayName", name)})
    return best[1] if best else None


class Football:
    """Fetches and remembers football state; ``refresh`` is a Feed fetch function."""

    def __init__(self, cfg: dict[str, Any], tz: str, on_event: Callable[[dict[str, Any]], None],
                 get_json: Callable[[str], Any] = http_json):
        self.cfg = cfg
        self.tz = ZoneInfo(tz)
        self.on_event = on_event
        self.get_json = get_json
        self.team_id: str = str(cfg.get("team_id") or "")
        self.team_league: str = cfg.get("league") or ""
        self.team_name: str = cfg.get("team") or ""
        self._schedule_cache: tuple[float, dict[str, Any]] | None = None
        self._ahead_cache: tuple[float, list[dict[str, Any]]] | None = None
        self._table_cache: tuple[float, dict[str, Any] | None] | None = None
        self._last_scores: dict[str, tuple[int | None, int | None]] = {}
        self._resolved = bool(self.team_id) or not self.team_name

    # -- team lookup -------------------------------------------------------
    def resolve_team(self) -> None:
        """Turn the configured name into an ESPN team id and home league.

        ESPN's search knows every club and national side and understands
        nicknames ("barca", "spurs"); the per-league team lists are the
        fallback (they can be empty between seasons, e.g. irl.1 in winter).
        """
        if self._resolved:
            return
        try:
            found = pick_search_result(self.get_json(SEARCH_URL.format(q=quote(self.team_name))),
                                       self.team_name, self.team_league)
        except FetchError:
            found = None
        if found:
            self.team_id = found["id"]
            self.team_league = self.team_league or found["league"]
            self.team_name = found["name"]
            self._resolved = True
            return
        leagues = [self.team_league] if self.team_league else list(self.cfg.get("leagues") or [])
        best: tuple[int, dict[str, str], str] | None = None
        for lg in leagues:
            try:
                hit = find_team(self.get_json(f"{BASE}/{lg}/teams"), self.team_name)
            except FetchError:
                continue
            if hit:
                score = max(name_score(self.team_name, hit["name"]), 1)
                if best is None or score > best[0]:
                    best = (score, hit, lg)
        if best:
            self.team_id, self.team_league, self.team_name = best[1]["id"], best[2], best[1]["name"]
        self._resolved = True

    # -- fetching ----------------------------------------------------------
    def _scoreboard(self, league: str) -> list[dict[str, Any]]:
        data = self.get_json(f"{BASE}/{league}/scoreboard")
        return [parse_event(e, league) for e in data.get("events") or []]

    def _schedule(self, now: datetime) -> dict[str, Any]:
        """Next fixture and last result for the followed team (cached 30 min)."""
        if self._schedule_cache and now.timestamp() - self._schedule_cache[0] < 1800:
            return self._schedule_cache[1]
        out: dict[str, Any] = {"next": None, "last": None}
        if self.team_id and self.team_league:
            base = f"{BASE}/{self.team_league}/teams/{self.team_id}/schedule"
            upcoming = [parse_event(e) for e in (self.get_json(base + "?fixture=true").get("events") or [])]
            played = [parse_event(e) for e in (self.get_json(base).get("events") or [])]
            future = sorted((m for m in upcoming if m["state"] == "pre" and m["start"]), key=lambda m: m["start"])
            past = sorted((m for m in played if m["state"] == "post" and m["start"]), key=lambda m: m["start"])
            out["next"] = future[0] if future else None
            out["last"] = past[-1] if past else None
        self._schedule_cache = (now.timestamp(), out)
        return out

    def refresh(self, now: datetime | None = None) -> tuple[dict[str, Any], float]:
        now = now or datetime.now(timezone.utc)
        self.resolve_team()
        leagues = list(dict.fromkeys(([self.team_league] if self.team_league else []) + list(self.cfg.get("leagues") or [])))
        matches: list[dict[str, Any]] = []
        errors = []
        for lg in leagues:
            try:
                matches.extend(self._scoreboard(lg))
            except FetchError as e:
                errors.append(str(e))
        if errors and not matches:
            raise FetchError(errors[0])

        today = now.astimezone(self.tz).date()

        def is_today(m: dict[str, Any]) -> bool:
            start = parse_iso(m["start"])
            return bool(start and start.astimezone(self.tz).date() == today)

        mine = next((m for m in matches if self.team_id and involves(m, self.team_id)
                     and (m["state"] == "in" or is_today(m))), None)
        sched = self._schedule(now) if self.team_id else {"next": None, "last": None}

        self._detect_goals(matches)

        order = {"in": 0, "pre": 1, "post": 2}
        others = [m for m in matches if m is not mine and (m["state"] == "in" or is_today(m))]
        others.sort(key=lambda m: (order.get(m["state"], 3), m["start"] or ""))

        upcoming = sorted((m for m in matches if m["state"] == "pre" and m is not mine
                           and m not in others and m["start"]), key=lambda m: m["start"])
        if not others and not upcoming:
            upcoming = self._look_ahead(now, leagues)

        live = any(m["state"] == "in" for m in matches)
        soon = any(m["state"] == "pre" and (parse_iso(m["start"]) or now) - now < timedelta(minutes=20) for m in matches)
        note = None
        if self.team_name and not self.team_id:
            note = f"Couldn't find a team called {self.team_name}"
        elif self.team_id and not mine and not sched["next"] and not sched["last"]:
            note = f"No fixtures listed for {self.team_name} right now"
        data = {
            "team": {"id": self.team_id or None, "name": self.team_name or None, "league": self.team_league or None},
            "note": note,
            "match": mine,
            "next": None if mine and mine["state"] != "post" else sched["next"],
            "last": sched["last"],
            "today": others[:8],
            "upcoming": upcoming[:4],
            "live": live,
            "table": self._table(now, played_today=mine is not None),
        }
        if data["table"]:
            ref = mine or sched["next"] or sched["last"] or {}
            data["table"] = {**data["table"], "league": ref.get("league_name") or data["table"]["name"]}
        return data, (30 if live or soon else 300)

    def _table(self, now: datetime, played_today: bool) -> dict[str, Any] | None:
        """The league table around your team. It only changes after games,
        so every 30 minutes on a day your team plays and every 3 hours
        otherwise. A failure keeps the last table."""
        if not (self.team_id and self.team_league):
            return None
        max_age = 1800 if played_today else 3 * 3600
        if self._table_cache and now.timestamp() - self._table_cache[0] < max_age:
            return self._table_cache[1]
        try:
            table = parse_standings(self.get_json(STANDINGS_URL.format(league=self.team_league)), self.team_id)
        except FetchError:
            table = self._table_cache[1] if self._table_cache else None
            self._table_cache = (now.timestamp() - max_age + 600, table)  # try again in 10 minutes
            return table
        self._table_cache = (now.timestamp(), table)
        return table

    def _look_ahead(self, now: datetime, leagues: list[str], days: int = 6) -> list[dict[str, Any]]:
        """The next matchday in your leagues when nothing is on today.

        ESPN's scoreboard only takes one date at a time, so walk forward day by
        day and stop at the first day with games. Cached for an hour.
        """
        if self._ahead_cache and now.timestamp() - self._ahead_cache[0] < 3600:
            return self._ahead_cache[1]
        found: list[dict[str, Any]] = []
        local = now.astimezone(self.tz).date()
        for i in range(1, days + 1):
            day = (local + timedelta(days=i)).strftime("%Y%m%d")
            for lg in leagues:
                try:
                    data = self.get_json(f"{BASE}/{lg}/scoreboard?dates={day}")
                except FetchError:
                    continue
                found.extend(parse_event(e, lg) for e in data.get("events") or [])
            found = [m for m in found if m["state"] == "pre" and m["start"]]
            if found:
                break
        found.sort(key=lambda m: m["start"])
        self._ahead_cache = (now.timestamp(), found[:6])
        return found[:6]

    def _detect_goals(self, matches: list[dict[str, Any]]) -> None:
        for m in matches:
            home, away = m.get("home") or {}, m.get("away") or {}
            cur = (home.get("score"), away.get("score"))
            prev = self._last_scores.get(m["id"])
            self._last_scores[m["id"]] = cur
            if prev is None or m["state"] != "in":
                continue
            for side, idx in (("home", 0), ("away", 1)):
                before, after = prev[idx], cur[idx]
                if before is not None and after is not None and after > before:
                    team = home if side == "home" else away
                    scorer = next((g for g in reversed(m["goals"]) if g["team_id"] == team.get("id")), None)
                    mine = bool(self.team_id and involves(m, self.team_id))
                    if not mine and self.team_id:
                        continue  # only shout about your own team's games
                    self.on_event({
                        "type": "goal",
                        "match_id": m["id"],
                        "team": team.get("name"),
                        "for_you": team.get("id") == self.team_id if self.team_id else None,
                        "score": f"{home.get('abbr')} {cur[0]}-{cur[1]} {away.get('abbr')}",
                        "player": scorer and scorer["player"],
                        "minute": scorer and scorer["minute"],
                    })
