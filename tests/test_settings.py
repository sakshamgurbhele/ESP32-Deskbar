import json
import os
import stat
import tempfile
import threading
import time
import unittest
from pathlib import Path

from server import config, settings
from server.app import Deskbar
from server.search import Search, league_label
from server.util import Feed

SECRET = "https://calendar.google.com/calendar/ical/someone%40gmail.com/private-0123abcd/basic.ics"


class ValidateTest(unittest.TestCase):
    def setUp(self):
        self.cfg = config.load(Path(tempfile.mkdtemp()))

    def ok(self, body):
        return settings.validate(body, self.cfg)

    def bad(self, body, msg):
        with self.assertRaises(settings.SettingsError) as cm:
            settings.validate(body, self.cfg)
        self.assertIn(msg, str(cm.exception))

    def test_refuses_keys_outside_the_list(self):
        self.bad({"lan": {"token": "x"}}, "can't change lan")
        self.bad({"port": 80}, "can't change port")

    def test_team(self):
        self.assertEqual(self.ok({"football": {"team": "Barcelona", "team_id": "83", "league": "esp.1"}})["football"],
                         {"team": "Barcelona", "team_id": "83", "league": "esp.1"})
        # clearing the team clears its id and league too
        self.assertEqual(self.ok({"football": {"team": "", "team_id": "83", "league": "esp.1"}})["football"],
                         {"team": "", "team_id": "", "league": ""})
        self.bad({"football": {"team": "X", "team_id": "83; rm"}}, "team id")
        self.bad({"football": {"team": "X", "league": "../etc"}}, "league")

    def test_pet(self):
        self.assertEqual(self.ok({"pet": {"kind": "dragon", "name": "  Ember  "}})["pet"], {"kind": "dragon", "name": "Ember"})
        self.bad({"pet": {"kind": "unicorn", "name": "x"}}, "pet kind")
        self.bad({"pet": {"kind": "cat", "name": ""}}, "can't be empty")
        self.bad({"pet": {"kind": "cat", "name": "x" * 17}}, "too long")

    def test_location_and_timezone(self):
        out = self.ok({"location": {"name": "Cork", "lat": 51.9, "lon": -8.47, "timezone": "Europe/Dublin"}})
        self.assertEqual(out["timezone"], "Europe/Dublin")
        self.bad({"location": {"name": "X", "lat": 91, "lon": 0}}, "latitude")
        self.bad({"location": {"name": "X", "lat": "53", "lon": 0}}, "must be a number")
        self.bad({"location": {"name": "X", "lat": 1, "lon": 1, "timezone": "Mars/Olympus"}}, "time zone")

    def test_screens(self):
        self.assertEqual(self.ok({"screens": ["pet", "home", "pet"]})["screens"], ["pet", "home"])
        self.bad({"screens": []}, "at least 1")
        self.bad({"screens": ["home", "tetris"]}, "unknown")

    def test_calendar_links(self):
        out = self.ok({"calendar": {"calendars": [{"url": SECRET.replace("https://", "webcal://")}], "holidays": False}})
        self.assertEqual(out["calendar"], {"ics_urls": [SECRET], "holidays_ics": ""})
        for url, msg in [("http://example.com/a.ics", "https://"), ("https://192.168.1.4/a.ics", "not this network"),
                         ("https://127.0.0.1/a.ics", "not this network"), ("https://printer.local/a.ics", "not this network")]:
            self.bad({"calendar": {"calendars": [{"url": url}]}}, msg)
        self.bad({"calendar": {"calendars": [{"index": 0}]}}, "gone")  # nothing saved yet
        self.bad({"calendar": {"calendars": [{"url": SECRET}] * 6}}, "up to 5")

    def test_speaker(self):
        self.assertEqual(self.ok({"speaker": {"name": "Kitchen speaker", "host": ""}})["speaker"], {"name": "Kitchen speaker", "host": ""})
        self.assertEqual(self.ok({"speaker": {"host": "192.168.1.20"}})["speaker"], {"host": "192.168.1.20"})
        self.bad({"speaker": {"host": "8.8.8.8"}}, "home network")
        self.bad({"speaker": {"host": "evil.example"}}, "IP like")
        self.bad({"speaker": {"chime_events": ["goal", "airhorn"]}}, "unknown")

    def test_numbers(self):
        self.assertEqual(self.ok({"focus": {"work_min": 50, "break_min": 10}})["focus"], {"work_min": 50, "break_min": 10, "flip": True})
        self.bad({"focus": {"work_min": 500}}, "between")
        self.bad({"focus": {"work_min": True}}, "must be a number")
        self.bad({"planes": {"radius_nm": 1}}, "between")

    def test_flip_and_spotify_switches(self):
        self.assertFalse(self.ok({"focus": {"flip": False}})["focus"]["flip"])
        self.assertEqual(self.ok({"spotify": {"enabled": False}})["spotify"], {"enabled": False})
        self.bad({"spotify": {"enabled": "yes"}}, "true or false")

    def test_visualiser_microphone_switch(self):
        self.assertEqual(self.ok({"music": {"mic": False}})["music"], {"mic": False})
        self.bad({"music": {"mic": 1}}, "true or false")
        self.bad({"music": "off"}, "must be an object")
        cfg = config.load(Path(tempfile.mkdtemp()))
        self.assertEqual(config.public_view(cfg)["music"], {"mic": True})  # what the bar reads


class ViewAndSaveTest(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp())

    def test_calendar_secret_never_leaves(self):
        cfg = config.load(self.root)
        cfg["calendar"]["ics_urls"] = [SECRET]
        v = settings.view(cfg)
        self.assertNotIn("private-0123abcd", json.dumps(v))
        self.assertEqual(v["calendar"]["calendars"], [{"index": 0, "label": "Google Calendar · som…@gmail.com"}])

    def test_save_keeps_other_keys_and_is_private(self):
        (self.root / "config.local.json").write_text(json.dumps({"lan": {"token": "keep"}, "screens": ["home", "pet"]}))
        settings.save(self.root, {"screens": ["pet"], "calendar": {"ics_urls": [SECRET]}})
        saved = json.loads((self.root / "config.local.json").read_text())
        self.assertEqual(saved["lan"], {"token": "keep"})
        self.assertEqual(saved["screens"], ["pet"])  # lists replace, never merge
        self.assertEqual(saved["calendar"]["ics_urls"], [SECRET])
        mode = stat.S_IMODE(os.stat(self.root / "config.local.json").st_mode)
        self.assertEqual(mode, 0o600)
        self.assertFalse(list(self.root.glob(".config*tmp")))

    def test_save_refuses_a_broken_file(self):
        (self.root / "config.local.json").write_text("[1, 2]")
        with self.assertRaises(settings.SettingsError):
            settings.save(self.root, {"screens": ["pet"]})


class ApplyTest(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp())
        self.app = Deskbar(config.load(self.root), self.root, offline=True)

    def test_changes_apply_without_restart(self):
        old_football = self.app.football
        r = self.app.update_settings({
            "football": {"team": "Arsenal", "team_id": "359", "league": "eng.1"},
            "pet": {"kind": "blob", "name": "Gloop"},
            "screens": ["home", "pet"],
            "focus": {"work_min": 50, "break_min": 10},
            "location": {"name": "Cork", "lat": 51.9, "lon": -8.47, "timezone": "Europe/London"},
        })
        self.assertTrue(r["ok"])
        self.assertIsNot(self.app.football, old_football)
        self.assertEqual(self.app.football.team_id, "359")
        self.assertEqual((self.app.pet.kind, self.app.pet.name), ("blob", "Gloop"))
        self.assertEqual(self.app.timer.work_s, 3000)
        self.assertEqual(self.app.planes.lat if hasattr(self.app.planes, "lat") else 51.9, 51.9)
        st = self.app.state()
        self.assertEqual(st["config"]["screens"], ["home", "pet"])
        self.assertEqual(st["config"]["timezone"], "Europe/London")
        self.assertEqual(st["config"]["team"], "Arsenal")
        # survives a restart
        again = Deskbar(config.load(self.root), self.root, offline=True)
        self.assertEqual(again.cfg["pet"]["name"], "Gloop")

    def test_nothing_changes_when_invalid(self):
        before = json.dumps(self.app.cfg, sort_keys=True)
        with self.assertRaises(settings.SettingsError):
            self.app.update_settings({"pet": {"kind": "cat", "name": "ok"}, "screens": []})
        self.assertEqual(json.dumps(self.app.cfg, sort_keys=True), before)
        self.assertFalse((self.root / "config.local.json").exists())


class FeedReplaceTest(unittest.TestCase):
    def test_a_slow_old_fetch_cannot_overwrite_new_data(self):
        release = threading.Event()

        def slow_old():
            release.wait(2)
            return "old", 60

        feed = Feed("x", slow_old)
        t = threading.Thread(target=feed.refresh)
        t.start()
        time.sleep(0.05)
        feed.replace(lambda: ("new", 60))
        feed.refresh()
        release.set()
        t.join()
        self.assertEqual(feed.data, "new")

    def test_replace_can_switch_a_feed_off(self):
        feed = Feed("x", lambda: ("a", 60))
        feed.refresh()
        feed.replace(lambda: ("b", 60), enabled=False)
        self.assertIsNone(feed.data)
        self.assertFalse(feed.enabled)


class SearchTest(unittest.TestCase):
    def test_teams(self):
        payload = {"items": [
            {"id": "360", "displayName": "Manchester United", "sport": "soccer", "type": "team", "defaultLeagueSlug": "eng.1",
             "abbreviation": "MAN", "logos": [{"href": "https://a.espncdn.com/x.png", "rel": ["full", "default"]}]},
            {"id": "20061", "displayName": "Manchester United", "sport": "soccer", "defaultLeagueSlug": "eng.w.1"},
            {"id": "9", "displayName": "Manchester Monarchs", "sport": "hockey"},
        ]}
        urls = []
        s = Search(get_json=lambda u: urls.append(u) or payload)
        out = s.teams("  man   united ")
        self.assertEqual([(t["id"], t["league_name"], t["logo"]) for t in out],
                         [("360", "Premier League", "https://a.espncdn.com/x.png")])
        self.assertIn("query=man%20united", urls[0])
        s.teams("MAN UNITED")
        self.assertEqual(len(urls), 1)  # cached
        self.assertEqual(s.teams("m"), [])

    def test_places(self):
        payload = {"results": [{"name": "Galway", "latitude": 53.27066, "longitude": -9.05679, "admin1": "Connacht",
                                "country": "Ireland", "timezone": "Europe/Dublin"}, {"name": "Nowhere"}]}
        out = Search(get_json=lambda u: payload).places("galway")
        self.assertEqual(out, [{"name": "Galway", "where": "Connacht, Ireland", "lat": 53.2707, "lon": -9.0568,
                                "timezone": "Europe/Dublin"}])

    def test_league_label(self):
        self.assertEqual(league_label("eng.1"), "Premier League")
        self.assertEqual(league_label("esp.2"), "Spain · tier 2")
        self.assertEqual(league_label("eng.fa_qual"), "England")
        self.assertEqual(league_label("zzz.9"), "zzz.9")


if __name__ == "__main__":
    unittest.main()
