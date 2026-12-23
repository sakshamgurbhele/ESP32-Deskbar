import copy
import json
import unittest
from datetime import datetime, timedelta, timezone
from pathlib import Path

from server.feeds import football, planes, weather, speaker
from server.util import FetchError

FIX = Path(__file__).parent / "fixtures"


def load(name):
    return json.loads((FIX / name).read_text())


class FootballParseTest(unittest.TestCase):
    def test_finished_match(self):
        ev = load("espn_eng.1_20261220.json")["events"][0]
        m = football.parse_event(ev, "eng.1")
        self.assertEqual(m["state"], "post")
        self.assertEqual(m["detail"], "FT")
        self.assertEqual(m["league_name"], "Premier League")
        self.assertEqual(m["home"]["abbr"], "BHA")
        self.assertIsInstance(m["home"]["score"], int)
        self.assertTrue(m["home"]["color"].startswith("#"))
        self.assertTrue(m["start"].endswith("Z"))
        for g in m["goals"]:
            self.assertIn("minute", g)

    def test_schedule_scores_are_objects(self):
        ev = load("espn_team83_results.json")["events"][-1]
        m = football.parse_event(ev)
        self.assertEqual(m["league"], "esp.1")
        self.assertIsInstance(m["home"]["score"], int)

    def test_fixture_has_no_score(self):
        ev = load("espn_team83_fixtures.json")["events"][0]
        m = football.parse_event(ev)
        self.assertEqual(m["state"], "pre")
        self.assertIsNone(m["home"]["score"])
        self.assertTrue(football.involves(m, "83"))

    def test_find_team(self):
        payload = {"sports": [{"leagues": [{"teams": [
            {"team": {"id": "83", "displayName": "Barcelona", "shortDisplayName": "Barcelona", "abbreviation": "BAR"}},
            {"team": {"id": "86", "displayName": "Real Madrid", "shortDisplayName": "Real Madrid", "abbreviation": "RMA"}},
        ]}]}]}
        self.assertEqual(football.find_team(payload, "real madrid")["id"], "86")
        self.assertEqual(football.find_team(payload, "BAR")["id"], "83")
        self.assertEqual(football.find_team(payload, "madrid")["id"], "86")
        self.assertIsNone(football.find_team(payload, "Arsenal"))


class TeamMatchingTest(unittest.TestCase):
    def test_name_score(self):
        self.assertEqual(football.name_score("Barcelona", "Barcelona"), 3)
        self.assertEqual(football.name_score("man united", "Manchester United"), 2)
        self.assertEqual(football.name_score("Brighton and Hove", "Brighton & Hove Albion"), 2)
        self.assertEqual(football.name_score("Atletico", "Atlético Madrid"), 2)
        self.assertEqual(football.name_score("Arsenal", "Chelsea"), 0)

    def test_search_skips_womens_and_youth_sides(self):
        payload = {"items": [
            {"id": "4178", "displayName": "Republic of Ireland", "sport": "soccer", "defaultLeagueSlug": "fifa.wworldq.uefa"},
            {"id": "476", "displayName": "Republic of Ireland", "sport": "soccer", "defaultLeagueSlug": "uefa.nations"},
            {"id": "9", "displayName": "Ireland", "sport": "rugby", "defaultLeagueSlug": "six.nations"},
        ]}
        self.assertEqual(football.pick_search_result(payload, "ireland")["id"], "476")
        self.assertEqual(football.pick_search_result(payload, "ireland women")["id"], "4178")

    def test_search_prefers_configured_league(self):
        payload = {"items": [
            {"id": "20232", "displayName": "Inter Miami CF", "sport": "soccer", "defaultLeagueSlug": "usa.1"},
            {"id": "110", "displayName": "Internazionale", "sport": "soccer", "defaultLeagueSlug": "ita.1"},
        ]}
        self.assertEqual(football.pick_search_result(payload, "inter")["id"], "20232")
        self.assertEqual(football.pick_search_result(payload, "inter", "ita.1")["id"], "110")
        self.assertIsNone(football.pick_search_result({"items": []}, "x"))

    def test_unknown_team_gives_a_note(self):
        fb = football.Football({"team": "Nobody FC", "leagues": ["eng.1"]}, "Europe/Dublin", lambda e: None,
                               get_json=lambda url: {"items": []} if "search" in url else {"events": [], "sports": []})
        data, _ = fb.refresh()
        self.assertIn("Couldn't find", data["note"])


class FootballRefreshTest(unittest.TestCase):
    def setUp(self):
        self.events = []
        self.board = load("espn_esp.1_20261220.json")
        self.responses = {}

    def get_json(self, url):
        for key, val in self.responses.items():
            if url.endswith(key):
                return val
        return {"events": []}

    def make(self, **cfg):
        base = {"team": "", "league": "", "team_id": "", "leagues": ["esp.1"]}
        base.update(cfg)
        return football.Football(base, "Europe/Dublin", self.events.append, get_json=self.get_json)

    def test_no_team_lists_todays_matches(self):
        self.responses = {"esp.1/scoreboard": self.board}
        fb = self.make()
        data, wait = fb.refresh(now=datetime(2026, 12, 20, 22, 0, tzinfo=timezone.utc))
        self.assertIsNone(data["match"])
        self.assertTrue(data["today"])
        self.assertEqual(wait, 300)

    def test_looks_ahead_when_nothing_today(self):
        future = copy.deepcopy(self.board)
        for ev in future["events"]:
            ev["competitions"][0]["status"]["type"]["state"] = "pre"
        self.responses = {"esp.1/scoreboard": {"events": []}, "dates=20261224": {"events": []},
                          "dates=20261225": future}
        fb = self.make()
        data, _ = fb.refresh(now=datetime(2026, 12, 23, 12, 0, tzinfo=timezone.utc))
        self.assertEqual(len(data["upcoming"]), len(future["events"]))
        self.assertEqual(data["today"], [])

    def test_goal_detection_for_followed_team(self):
        board = copy.deepcopy(self.board)
        ev = board["events"][0]
        comp = ev["competitions"][0]
        comp["status"]["type"].update({"state": "in", "shortDetail": "60'"})
        comp["status"]["displayClock"] = "60'"
        home = next(c for c in comp["competitors"] if c["homeAway"] == "home")
        team_id = home["team"]["id"]
        home["score"] = "0"
        away = next(c for c in comp["competitors"] if c["homeAway"] == "away")
        away["score"] = "0"
        comp["details"] = []
        self.responses = {"esp.1/scoreboard": board, "schedule?fixture=true": {"events": []}, "schedule": {"events": []}}
        fb = self.make(team_id=team_id, league="esp.1")
        now = datetime.fromisoformat(ev["date"].replace("Z", "+00:00"))
        data, wait = fb.refresh(now=now)
        self.assertEqual(data["match"]["state"], "in")
        self.assertEqual(wait, 30)
        self.assertEqual(self.events, [])

        home["score"] = "1"
        comp["details"] = [{"scoringPlay": True, "team": {"id": team_id}, "clock": {"displayValue": "61'"},
                            "athletesInvolved": [{"shortName": "R. Scorer"}]}]
        fb.refresh(now=now)
        self.assertEqual(len(self.events), 1)
        goal = self.events[0]
        self.assertEqual(goal["type"], "goal")
        self.assertTrue(goal["for_you"])
        self.assertEqual(goal["player"], "R. Scorer")
        self.assertIn("1-0", goal["score"])

        away["score"] = "1"
        fb.refresh(now=now)
        self.assertEqual(len(self.events), 2)
        self.assertFalse(self.events[1]["for_you"])


class PlanesTest(unittest.TestCase):
    def test_filters_ground_clutter(self):
        tower = {"hex": "1", "flight": "00000000", "r": "TWR", "t": "TWR", "alt_baro": "ground"}
        heli = {"hex": "2", "flight": "@@@@@@@@", "r": "272", "t": "EC35", "alt_baro": 1075, "gs": 69, "dst": 11.5, "dir": 276}
        taxi = {"hex": "3", "flight": "RYR18EA ", "r": "EI-HGH", "t": "B38M", "alt_baro": "ground", "dst": 4.4, "dir": 353}
        car = {"hex": "4", "alt_baro": "ground", "dst": 4.0, "dir": 1}
        self.assertIsNone(planes.parse_aircraft(tower))
        self.assertIsNone(planes.parse_aircraft(car))
        h = planes.parse_aircraft(heli)
        self.assertIsNone(h["callsign"])
        self.assertEqual(h["type_name"], "EC135 heli")
        t = planes.parse_aircraft(taxi)
        self.assertTrue(t["on_ground"])
        self.assertEqual(t["airline"], "Ryanair")

    def test_compass(self):
        self.assertEqual(planes.compass(0), "N")
        self.assertEqual(planes.compass(350), "N")
        self.assertEqual(planes.compass(46), "NE")
        self.assertEqual(planes.compass(275), "W")

    def test_route_parse_and_sanity(self):
        route = planes.parse_route(load("adsbdb_route.json"))
        self.assertEqual((route["from"], route["to"]), ("ARN", "DUB"))
        self.assertEqual(route["airline"], "Ryanair")
        dublin = (53.42, -6.27)
        self.assertTrue(planes.route_fits(route, *dublin, alt_ft=1500))     # landing at DUB
        bod_opo = {"from_pos": (44.83, -0.72), "to_pos": (41.24, -8.68)}
        self.assertFalse(planes.route_fits(bod_opo, *dublin))                # stale callsign
        snn_mla = {"from_pos": (52.70, -8.92), "to_pos": (35.86, 14.48)}
        self.assertFalse(planes.route_fits(snn_mla, 53.40, -6.20, alt_ft=1275))  # low, far from both
        self.assertTrue(planes.route_fits(snn_mla, 53.40, -6.20, alt_ft=36000))  # cruising past is fine
        self.assertTrue(planes.route_fits({}, *dublin))                       # nothing to judge

    def test_refresh(self):
        payload = load("adsb_point.json")
        routes = {"RYR": load("adsbdb_route.json")}

        def get_json(url):
            if "adsb.fi" in url:
                return payload
            return routes["RYR"]

        p = planes.Planes({"radius_nm": 15}, 53.35, -6.26, get_json=get_json)
        data, wait = p.refresh()
        self.assertEqual(wait, 20)
        self.assertEqual((data["source"], data["source_url"]), ("adsb.fi", "https://adsb.fi"))
        self.assertEqual(data["count"], len(data["list"]) if data["count"] <= 6 else data["count"])
        dists = [x["dist_nm"] for x in data["list"]]
        self.assertEqual(dists, sorted(dists))
        if data["nearest"]:
            self.assertIn("from_dir", data["nearest"])


class TableTest(unittest.TestCase):
    """The league table around your team (ESPN standings, LaLiga 2026-27 after 18 games)."""

    def setUp(self):
        self.payload = load("espn_esp.1_standings.json")

    def test_top_of_the_table(self):
        t = football.parse_standings(self.payload, "83")
        self.assertEqual((t["size"], t["rank"]), (20, 1))
        self.assertEqual([r["abbr"] for r in t["rows"]], ["BAR", "RMA", "ATM", "BET", "SEV"])
        self.assertEqual((t["rows"][0]["played"], t["rows"][0]["points"], t["rows"][0]["gd"]), (18, 51, 53))
        self.assertEqual([r["mine"] for r in t["rows"]], [True, False, False, False, False])

    def test_middle_and_bottom(self):
        mid = football.parse_standings(self.payload, "89")  # Real Sociedad, 8th
        self.assertEqual([r["rank"] for r in mid["rows"]], [6, 7, 8, 9, 10])
        last_id = football.parse_standings(self.payload, "x")["rows"][0]["id"]
        bottom_id = [e["team"]["id"] for e in self.payload["children"][0]["standings"]["entries"]
                     if [x for x in e["stats"] if x["name"] == "rank"][0]["value"] == 20][0]
        bottom = football.parse_standings(self.payload, str(bottom_id))
        self.assertEqual([r["rank"] for r in bottom["rows"]], [16, 17, 18, 19, 20])
        self.assertTrue(bottom["rows"][-1]["mine"])
        self.assertEqual(last_id, "83")

    def test_team_not_in_table_and_bad_payloads(self):
        t = football.parse_standings(self.payload, "9999")
        self.assertIsNone(t["rank"])
        self.assertEqual(t["rows"][0]["rank"], 1)
        self.assertIsNone(football.parse_standings({}, "83"))
        self.assertIsNone(football.parse_standings({"children": [{"standings": {"entries": []}}]}, "83"))

    def test_cached_and_kept_when_espn_fails(self):
        calls = []

        def get_json(url):
            calls.append(url)
            if "standings" in url:
                if len([c for c in calls if "standings" in c]) > 1:
                    raise FetchError("HTTP 500 from site.api.espn.com")
                return self.payload
            return {"events": []}

        fb = football.Football({"team": "Barcelona", "team_id": "83", "league": "esp.1", "leagues": []},
                               "Europe/Dublin", lambda e: None, get_json=get_json)
        t0 = datetime(2026, 12, 22, 22, 0, tzinfo=timezone.utc)
        first = fb._table(t0, played_today=False)
        self.assertEqual(first["rank"], 1)
        fb._table(t0 + timedelta(hours=2), played_today=False)
        self.assertEqual(len([c for c in calls if "standings" in c]), 1)  # cached for 3 hours
        kept = fb._table(t0 + timedelta(hours=4), played_today=False)  # ESPN fails: keep the last one
        self.assertEqual(kept["rank"], 1)
        self.assertEqual(len([c for c in calls if "standings" in c]), 2)
        fb._table(t0 + timedelta(hours=4, minutes=5), played_today=False)
        self.assertEqual(len([c for c in calls if "standings" in c]), 2)  # waits 10 minutes before retrying
        fb._table(t0 + timedelta(hours=4, minutes=11), played_today=False)
        self.assertEqual(len([c for c in calls if "standings" in c]), 3)

    def test_no_team_no_table(self):
        fb = football.Football({"leagues": []}, "Europe/Dublin", lambda e: None, get_json=lambda u: {"events": []})
        self.assertIsNone(fb._table(datetime(2026, 12, 22, tzinfo=timezone.utc), False))


class PlaneGuessTest(unittest.TestCase):
    """No usable route: a low plane near a known airport is leaving or landing there."""

    DUB = {"from": "DUB", "from_city": "Dublin", "from_pos": (53.4213, -6.2701),
           "to": "AGP", "to_city": "Malaga", "to_pos": (36.6749, -4.4991)}

    def setUp(self):
        self.p = planes.Planes({"radius_nm": 15}, 53.35, -6.26, get_json=lambda u: {})
        self.p._learn(self.DUB)

    def plane(self, **kw):
        base = {"lat": 53.45, "lon": -6.40, "alt_ft": 2500, "climb_fpm": 0, "track": 90, "airline": "Ryanair"}
        return {**base, **kw}

    def test_learns_only_nearby_airports(self):
        self.assertEqual(list(self.p.airports), ["DUB"])  # Malaga is 1,000 nm away
        self.assertEqual(self.p.airports["DUB"][0], "Dublin")
        self.p._learn({"from": "XXX", "from_pos": (None, None)})
        self.assertEqual(list(self.p.airports), ["DUB"])

    def test_climbing_and_descending(self):
        up = self.p.guess_route(self.plane(climb_fpm=1800, track=270))
        self.assertEqual((up["from"], up["from_city"], up["to"], up["guess"]), ("DUB", "Dublin", None, "leaving"))
        down = self.p.guess_route(self.plane(climb_fpm=-800, track=270))
        self.assertEqual((down["from"], down["to"], down["to_city"], down["guess"]), (None, "DUB", "Dublin", "landing"))
        self.assertEqual(down["airline"], "Ryanair")

    def test_level_goes_by_where_it_points(self):
        # the plane is north-west of the runway: pointing south-east is towards it
        self.assertEqual(self.p.guess_route(self.plane(alt_ft=400, track=110))["guess"], "landing")
        self.assertEqual(self.p.guess_route(self.plane(alt_ft=3000, track=290))["guess"], "leaving")
        self.assertIsNone(self.p.guess_route(self.plane(alt_ft=5000, track=290)))  # level and higher: can't tell
        self.assertIsNone(self.p.guess_route(self.plane(track=None, climb_fpm=None)))

    def test_too_high_too_far_or_nothing_learned(self):
        self.assertIsNone(self.p.guess_route(self.plane(alt_ft=12000, climb_fpm=-1500)))
        self.assertIsNone(self.p.guess_route(self.plane(lat=53.7, lon=-6.9, climb_fpm=-1500)))  # 28 nm out
        empty = planes.Planes({}, 53.35, -6.26, get_json=lambda u: {})
        self.assertIsNone(empty.guess_route(self.plane(climb_fpm=-1500)))

    def test_bearing(self):
        self.assertAlmostEqual(planes.bearing_deg((53.0, -6.0), (54.0, -6.0)), 0, places=3)
        self.assertAlmostEqual(planes.bearing_deg((53.0, -6.0), (53.0, -5.0)), 90, delta=0.5)
        self.assertAlmostEqual(planes.bearing_deg((53.0, -6.0), (52.0, -6.0)), 180, places=3)

    def test_stale_route_falls_back_to_the_guess(self):
        def route(cs, o, d):
            return {"response": {"flightroute": {"callsign": cs, "airline": {"name": "x"},
                    "origin": {"iata_code": o[0], "municipality": o[1], "latitude": o[2], "longitude": o[3]},
                    "destination": {"iata_code": d[0], "municipality": d[1], "latitude": d[2], "longitude": d[3]}}}}
        dub, agp = ("DUB", "Dublin", 53.4213, -6.2701), ("AGP", "Malaga", 36.6749, -4.4991)
        ein, vlc = ("EIN", "Eindhoven", 51.4501, 5.3745), ("VLC", "Valencia", 39.4893, -0.4816)
        routes = {"EIN58K": route("EIN58K", agp, dub), "RYR5FU": route("RYR5FU", ein, vlc)}  # as adsbdb had them
        ac = [{"hex": "a", "flight": "RYR5FU", "alt_baro": 3075, "baro_rate": 1500, "gs": 200, "track": 260,
               "lat": 53.39, "lon": -6.42, "dst": 6.7, "dir": 290, "t": "B738"},
              {"hex": "b", "flight": "EIN58K", "alt_baro": 2400, "baro_rate": -800, "gs": 160, "track": 280,
               "lat": 53.40, "lon": -6.05, "dst": 7.6, "dir": 60, "t": "A320"}]

        def get_json(url):
            if "adsb.fi" in url:
                return {"ac": ac}
            return routes[url.rsplit("/", 1)[1]]

        data, _ = planes.Planes({"radius_nm": 15}, 53.35, -6.26, get_json=get_json).refresh()
        by = {x["callsign"]: x["route"] for x in data["list"]}
        self.assertEqual((by["EIN58K"]["from"], by["EIN58K"]["to"]), ("AGP", "DUB"))
        self.assertNotIn("guess", by["EIN58K"])
        # not "Eindhoven to Valencia" while climbing out of Dublin at 3,000 ft
        self.assertEqual((by["RYR5FU"]["from"], by["RYR5FU"]["guess"]), ("DUB", "leaving"))


class PlaneSourcesTest(unittest.TestCase):
    """adsb.fi first, adsb.lol if it fails, and a source that says 429 is left alone."""

    def setUp(self):
        self.calls, self.now = [], 1000.0
        self.answers = {"adsb.fi": {"ac": []}, "adsb.lol": {"ac": []}}
        self.p = planes.Planes({"radius_nm": 15, "routes": False}, 53.35, -6.26, get_json=self.get_json)
        self.p.clock = lambda: self.now

    def get_json(self, url):
        name = "adsb.fi" if "adsb.fi" in url else "adsb.lol"
        self.calls.append(name)
        answer = self.answers[name]
        if isinstance(answer, Exception):
            raise answer
        return answer

    def test_asks_adsb_fi_with_the_v3_url(self):
        urls = []
        self.p.get_json = lambda u: urls.append(u) or {"ac": []}
        self.p.refresh()
        self.assertEqual(urls, ["https://opendata.adsb.fi/api/v3/lat/53.3500/lon/-6.2600/dist/15"])

    def test_falls_back_when_adsb_fi_is_down(self):
        self.answers["adsb.fi"] = FetchError("can't reach opendata.adsb.fi: timed out")
        data, _ = self.p.refresh()
        self.assertEqual(data["source"], "adsb.lol")
        self.assertEqual(self.calls, ["adsb.fi", "adsb.lol"])
        self.calls.clear()
        self.p.refresh()  # not a 429: try adsb.fi again next time
        self.assertEqual(self.calls, ["adsb.fi", "adsb.lol"])

    def test_429_rests_the_source_for_as_long_as_it_asks(self):
        self.answers["adsb.fi"] = FetchError("HTTP 429 from opendata.adsb.fi", 429, 120)
        self.p.refresh()
        self.calls.clear()
        self.answers["adsb.fi"] = {"ac": []}
        self.now += 100
        self.assertEqual(self.p.refresh()[0]["source"], "adsb.lol")
        self.assertEqual(self.calls, ["adsb.lol"])  # adsb.fi not asked during its break
        self.now += 30
        self.calls.clear()
        self.assertEqual(self.p.refresh()[0]["source"], "adsb.fi")
        self.assertEqual(self.calls, ["adsb.fi"])

    def test_429_without_a_time_and_a_daily_reset_are_capped(self):
        self.answers["adsb.fi"] = FetchError("HTTP 429", 429, None)
        self.answers["adsb.lol"] = FetchError("HTTP 429", 429, 6517 * 10)
        with self.assertRaises(FetchError) as e:
            self.p.refresh()
        self.assertIn("adsb.fi asked for a break (10 min)", str(e.exception))
        self.assertIn("adsb.lol asked for a break (6 h)", str(e.exception))
        self.calls.clear()
        self.now += 601
        self.answers["adsb.fi"] = {"ac": []}
        self.assertEqual(self.p.refresh()[0]["source"], "adsb.fi")

    def test_retry_after_headers(self):
        from server.util import _retry_after
        self.assertEqual(_retry_after({"Retry-After": "30"}), 30)
        self.assertEqual(_retry_after({"X-RateLimit-Reset": "6517"}), 6517)
        self.assertIsNone(_retry_after({"Retry-After": "Wed, 21 Oct 2015 07:28:00 GMT"}))
        self.assertIsNone(_retry_after({}))


class WeatherTest(unittest.TestCase):
    def test_parse(self):
        w = weather.parse(load("meteo.json"))
        self.assertIsInstance(w["temp"], int)
        self.assertIn(w["icon"], {"clear", "partly", "cloud", "fog", "drizzle", "rain", "showers", "snow", "storm"})
        self.assertEqual(len(w["hours"]), 6)
        self.assertRegex(w["sunrise"], r"^\d\d:\d\d$")

    def test_three_day_forecast(self):
        payload = load("meteo.json")
        payload["daily"] = {
            "time": ["2026-12-22", "2026-12-23", "2026-12-24", "2026-12-25"],
            "sunrise": ["2026-12-22T08:38"] * 4, "sunset": ["2026-12-22T16:08"] * 4,
            "temperature_2m_max": [9.4, 10.6, 8.2, 7.5], "temperature_2m_min": [3.8, 5.1, 2.4, -0.6],
            "weather_code": [2, 61, 3, 71], "precipitation_probability_max": [29, 85, 10, 40],
        }
        w = weather.parse(payload)
        self.assertEqual(w["high"], 9)  # today stays in high/low
        self.assertEqual([d["day"] for d in w["days"]], ["Wed", "Thu", "Fri"])
        self.assertEqual(w["days"][0], {"day": "Wed", "date": "2026-12-23", "label": "Light rain", "icon": "rain",
                                        "high": 11, "low": 5, "rain_pct": 85})
        self.assertEqual(w["days"][2]["low"], -1)
        self.assertEqual(w["days"][2]["icon"], "snow")

    def test_forecast_missing_or_short(self):
        w = weather.parse(load("meteo.json"))  # recorded with one day only
        self.assertEqual(w["days"], [])
        payload = load("meteo.json")
        payload["daily"] = {"time": ["2026-12-22", "2026-12-23", "bad"], "temperature_2m_max": [9, None]}
        w = weather.parse(payload)
        self.assertEqual(len(w["days"]), 1)  # the bad date is skipped, missing numbers are None
        self.assertEqual(w["days"][0]["high"], None)
        self.assertEqual(w["days"][0]["rain_pct"], None)

    def test_unknown_code(self):
        self.assertEqual(weather.describe(1234), ("Unknown", "cloud"))
        self.assertEqual(weather.describe(None), ("Unknown", "cloud"))


class SpeakerImageTest(unittest.TestCase):
    def test_spotify_small_cover(self):
        url = "https://i.scdn.co/image/ab67616d0000b27303d5016697846304152cd126"
        self.assertEqual(speaker.small_image(url), "https://i.scdn.co/image/ab67616d0000485103d5016697846304152cd126")
        self.assertEqual(speaker.small_image("https://x/y.jpg"), "https://x/y.jpg")
        self.assertIsNone(speaker.small_image(None))

    def test_chimes_need_lan(self):
        sp = speaker.Speaker({"chimes": True, "chime_events": ["goal"]}, base_url=lambda: None, discover=lambda: [])
        self.assertFalse(sp.chimes_status()["enabled"])
        result = sp.chime("goal")
        self.assertTrue(result["skipped"])

    def test_picks_speaker_by_name(self):
        devs = [{"host": "10.0.0.2", "name": "Bedroom"}, {"host": "10.0.0.3", "name": "Kitchen speaker"}]
        sp = speaker.Speaker({"name": "kitchen"}, base_url=lambda: None, discover=lambda: devs)
        self.assertEqual(sp.find(), "10.0.0.3")
        self.assertEqual(sp.name, "Kitchen speaker")


if __name__ == "__main__":
    unittest.main()
