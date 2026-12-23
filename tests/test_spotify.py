import tempfile
import unittest
from pathlib import Path

from server import config
from server.app import Deskbar
from server.cast import CastError
from server.feeds import spotify_mac
from server.feeds.spotify_mac import SEP, SpotifyMac, parse_status

PLAYING = SEP.join(["playing", "Haule Haule Chalo Mere Sajna", "Asha Bhosle", "Golden Hits", "214000", "61,5",
                    "https://i.scdn.co/image/ab67616d0000b273abcdef", "45", "spotify:track:123", "false"])


class ParseTest(unittest.TestCase):
    def test_playing(self):
        st = parse_status(PLAYING + "\n")
        self.assertEqual(st["state"], "PLAYING")
        self.assertEqual((st["title"], st["artist"], st["duration"], st["position"], st["volume"]),
                         ("Haule Haule Chalo Mere Sajna", "Asha Bhosle", 214, 62, 0.45))
        self.assertEqual(st["image_small"], "https://i.scdn.co/image/ab67616d00004851abcdef")
        self.assertFalse(st["is_ad"])

    def test_closed_and_stopped(self):
        self.assertEqual(parse_status("off"), {"running": False, "state": None})
        self.assertEqual(parse_status("stopped"), {"running": True, "state": "IDLE"})
        with self.assertRaises(ValueError):
            parse_status("playing" + SEP + "half")


class FeedTest(unittest.TestCase):
    def test_never_runs_applescript_when_spotify_is_closed(self):
        calls = []
        s = SpotifyMac({}, run=lambda script: calls.append(script) or "", is_running=lambda: False)
        data, interval = s.refresh()
        self.assertEqual((data["running"], interval, calls), (False, 10, []))
        with self.assertRaises(OSError):
            s.control("next")
        self.assertEqual(calls, [])

    def test_controls(self):
        calls = []
        s = SpotifyMac({}, run=lambda script: calls.append(script) or "", is_running=lambda: True)
        s.control("next")
        s.control("toggle")
        s.control("volume", 0.3)
        self.assertEqual(calls, ['tell application "Spotify" to next track', 'tell application "Spotify" to playpause',
                                 'tell application "Spotify" to set sound volume to 30'])
        for bad in [("rm", None), ("volume", 3.0), ("volume", None)]:
            with self.assertRaises(ValueError):
                s.control(*bad)

    def test_status_script_only_talks_to_spotify_if_it_is_open(self):
        self.assertIn('if application "Spotify" is running', spotify_mac.STATUS_SCRIPT)


class MusicSourceTest(unittest.TestCase):
    def setUp(self):
        root = Path(tempfile.mkdtemp())
        self.app = Deskbar(config.load(root), root, offline=True)
        self.sent = []
        self.app.speaker.control = lambda a, v=None: self.sent.append(("speaker", a)) or {"ok": True}
        self.app.spotify.control = lambda a, v=None: self.sent.append(("spotify", a)) or {"ok": True}

    def set(self, speaker=None, spotify=None):
        self.app.feeds["speaker"].data = speaker
        self.app.feeds["spotify"].data = spotify

    def test_speaker_wins_while_it_plays(self):
        self.set({"found": True, "name": "Kitchen speaker", "state": "PLAYING", "title": "A"}, parse_status(PLAYING))
        m = self.app.music()
        self.assertEqual((m["source"], m["where"], m["title"]), ("speaker", "Kitchen speaker", "A"))

    def test_spotify_when_speaker_is_idle(self):
        self.set({"found": True, "name": "Kitchen speaker", "state": None}, parse_status(PLAYING))
        m = self.app.music()
        self.assertEqual((m["source"], m["where"], m["artist"]), ("spotify", "Spotify on this Mac", "Asha Bhosle"))
        self.app.post("/api/music", {"action": "next"})
        self.assertEqual(self.sent, [("spotify", "next")])

    def test_nothing_anywhere(self):
        self.set(None, {"running": False, "state": None})
        self.assertIsNone(self.app.music()["source"])
        with self.assertRaises(CastError):  # the HTTP layer turns this into a 502
            self.app.post("/api/music", {"action": "toggle"})

    def test_state_includes_music(self):
        self.assertIn("music", self.app.state())


if __name__ == "__main__":
    unittest.main()
