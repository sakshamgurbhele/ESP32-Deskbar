import time
import unittest
import wave
import io
import tempfile
from pathlib import Path

from server import sounds
from server.state import Alerts, ClaudeLight, FocusTimer, Pet


class Clock:
    def __init__(self, t: float):
        self.t = t

    def __call__(self) -> float:
        return self.t

    def advance(self, s: float) -> None:
        self.t += s


def local_ts(hour: int, minute: int = 0) -> float:
    """A timestamp at the given local wall time, today."""
    lt = time.localtime()
    return time.mktime((lt.tm_year, lt.tm_mon, lt.tm_mday, hour, minute, 0, 0, 0, -1))


class ClaudeLightTest(unittest.TestCase):
    def setUp(self):
        self.clock = Clock(local_ts(14))
        self.alerts = Alerts(clock=self.clock)
        self.light = ClaudeLight(self.alerts, done_fade_s=600, clock=self.clock)

    def send(self, event, sid="s1", **extra):
        return self.light.handle({"hook_event_name": event, "session_id": sid, "cwd": "/Users/x/deskbar", **extra})

    def test_lifecycle(self):
        self.assertEqual(self.send("SessionStart")["state"], "idle")
        s = self.send("UserPromptSubmit")
        self.assertEqual(s["state"], "working")
        self.assertEqual(s["project"], "deskbar")
        s = self.send("PreToolUse", tool_name="Bash")
        self.assertEqual(s["tool"], "Bash")
        s = self.send("Notification", message="Claude needs your permission to use Bash")
        self.assertEqual(s["state"], "needs_you")
        self.assertIn("permission", s["message"])
        self.send("PreToolUse", tool_name="Bash")
        s = self.send("Stop")
        self.assertEqual(s["state"], "done")
        self.assertEqual(s["finished_today"], 1)
        kinds = [a["kind"] for a in self.alerts.recent()]
        self.assertEqual(kinds, ["claude_needs_you", "claude_done"])

    def test_done_fades_to_idle(self):
        self.send("UserPromptSubmit")
        self.send("Stop")
        self.clock.advance(601)
        self.assertEqual(self.light.summary()["state"], "idle")

    def test_needs_you_beats_working_across_sessions(self):
        self.send("UserPromptSubmit", sid="a")
        self.send("UserPromptSubmit", sid="b")
        self.send("Notification", sid="b", message="Waiting")
        s = self.light.summary()
        self.assertEqual(s["state"], "needs_you")
        self.assertEqual(s["sessions"], 2)
        self.assertEqual(s["working"], 1)
        self.assertEqual(s["waiting"], 1)

    def test_session_end_and_stale(self):
        self.send("UserPromptSubmit", sid="a")
        self.send("SessionEnd", sid="a")
        self.assertEqual(self.light.summary()["sessions"], 0)
        self.send("UserPromptSubmit", sid="b")
        self.clock.advance(3601)
        self.assertEqual(self.light.summary()["sessions"], 0)

    def test_subagent_stop_keeps_working(self):
        self.send("UserPromptSubmit")
        self.assertEqual(self.send("SubagentStop")["state"], "working")


class FocusTimerTest(unittest.TestCase):
    def setUp(self):
        self.clock = Clock(local_ts(10))
        self.alerts = Alerts(clock=self.clock)
        self.timer = FocusTimer(self.alerts, work_min=25, break_min=5, clock=self.clock)
        self.completed = []
        self.timer.on_complete.append(self.completed.append)

    def test_full_cycle(self):
        st = self.timer.action("start")
        self.assertEqual(st["phase"], "work")
        self.assertEqual(st["left_s"], 1500)
        self.clock.advance(600)
        self.assertEqual(self.timer.status()["left_s"], 900)
        self.clock.advance(900)
        st = self.timer.status()
        self.assertEqual(st["phase"], "break")
        self.assertEqual(st["left_s"], 300)
        self.assertEqual(st["done_today"], 1)
        self.assertEqual(st["minutes_today"], 25)
        self.clock.advance(300)
        st = self.timer.status()
        self.assertEqual(st["phase"], "idle")
        self.assertEqual(self.completed, ["work_done", "break_done"])
        self.assertEqual([a["kind"] for a in self.alerts.recent(max_age=10**9)], ["focus", "focus"])

    def test_pause_resume(self):
        self.timer.action("start")
        self.clock.advance(100)
        st = self.timer.action("pause")
        self.assertTrue(st["paused"])
        self.clock.advance(1000)
        self.assertEqual(self.timer.status()["left_s"], 1400)
        self.timer.action("resume")
        self.clock.advance(400)
        self.assertEqual(self.timer.status()["left_s"], 1000)

    def test_toggle_and_skip(self):
        self.assertEqual(self.timer.action("toggle")["phase"], "work")
        self.assertTrue(self.timer.action("toggle")["paused"])
        self.assertEqual(self.timer.action("skip")["phase"], "break")
        self.assertEqual(self.timer.action("skip")["phase"], "idle")
        with self.assertRaises(ValueError):
            self.timer.action("explode")

    def test_long_absence(self):
        self.timer.action("start")
        self.clock.advance(3 * 3600)
        st = self.timer.status()
        self.assertEqual(st["phase"], "idle")
        self.assertEqual(st["done_today"], 1)



    # -- flip to focus ----------------------------------------------------------
    def test_face_down_starts_and_picking_up_pauses(self):
        st = self.timer.action("face_down")
        self.assertEqual((st["phase"], st["running"], st["face_down"]), ("work", True, True))
        self.clock.advance(600)
        st = self.timer.action("face_up")
        self.assertEqual((st["phase"], st["paused"], st["left_s"]), ("work", True, 900))
        st = self.timer.action("face_down")
        self.assertTrue(st["running"])
        self.clock.advance(60)
        self.assertEqual(self.timer.action("face_up")["left_s"], 840)  # resumed sessions pause, never cancel

    def test_picking_up_straight_away_cancels(self):
        self.timer.action("face_down")
        self.clock.advance(5)
        st = self.timer.action("face_up")
        self.assertEqual((st["phase"], st["paused"], st["face_down"]), ("idle", False, False))

    def test_flip_leaves_a_manual_timer_alone(self):
        self.timer.action("start")
        self.timer.action("face_down")  # already running: nothing to do
        self.clock.advance(5)
        st = self.timer.action("face_up")
        self.assertTrue(st["running"])  # it wasn't started by the flip, so picking up doesn't stop it

    def test_face_down_during_break_starts_the_next_round(self):
        self.timer.action("break")
        st = self.timer.action("face_down")
        self.assertEqual((st["phase"], st["left_s"]), ("work", 1500))

    def test_session_finishing_face_down_then_picked_up(self):
        self.timer.action("face_down")
        self.clock.advance(1500)
        self.timer.tick()
        st = self.timer.action("face_up")
        self.assertEqual((st["phase"], st["running"], st["done_today"]), ("break", True, 1))

    def test_flip_can_be_turned_off(self):
        self.timer.flip = False
        st = self.timer.action("face_down")
        self.assertEqual((st["phase"], st["face_down"], st["flip"]), ("idle", True, False))

class PetTest(unittest.TestCase):
    def test_decay_and_feeding(self):
        clock = Clock(local_ts(12))
        pet = Pet("cat", "Mochi", clock=clock)
        start = pet.status()
        clock.advance(5 * 3600)
        later = pet.status()
        self.assertLess(later["fullness"], start["fullness"])
        self.assertLess(later["happiness"], start["happiness"])
        fed = pet.action("feed")
        self.assertGreater(fed["fullness"], later["fullness"])
        self.assertEqual(fed["mood"], "eat")

    def test_hungry_and_night(self):
        clock = Clock(local_ts(12))
        pet = Pet("dog", "Rex", clock=clock)
        clock.advance(9 * 3600)  # 21:00, no food all afternoon
        self.assertEqual(pet.status()["mood"], "hungry")
        night = Clock(local_ts(2))
        sleepy = Pet("dog", "Rex", clock=night)
        self.assertEqual(sleepy.status()["mood"], "sleep")

    def test_cheer_and_persist(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "pet.json"
            clock = Clock(local_ts(15))
            pet = Pet("cat", "Mochi", path=path, clock=clock)
            before = pet.status()["happiness"]
            pet.cheer("goal")
            st = pet.status()
            self.assertEqual(st["mood"], "celebrate")
            self.assertGreater(st["happiness"], before)
            again = Pet("cat", "Mochi", path=path, clock=clock)
            self.assertEqual(again.status()["happiness"], st["happiness"])

    def test_unknown_action(self):
        with self.assertRaises(ValueError):
            Pet().action("teleport")


class AlertsTest(unittest.TestCase):
    def test_since_and_age(self):
        clock = Clock(1000)
        alerts = Alerts(clock=clock)
        a = alerts.push("test", "One")
        alerts.push("test", "Two")
        self.assertEqual([x["title"] for x in alerts.recent(since_id=a["id"])], ["Two"])
        clock.advance(500)
        self.assertEqual(alerts.recent(), [])

    def test_listener_errors_are_contained(self):
        alerts = Alerts()
        alerts.listeners.append(lambda a: 1 / 0)
        alerts.push("x", "still works")
        self.assertEqual(len(alerts.recent()), 1)


class SoundsTest(unittest.TestCase):
    def test_every_chime_is_valid_wav(self):
        for name in sounds.CHIMES:
            data = sounds.get(name)
            with wave.open(io.BytesIO(data)) as w:
                self.assertEqual(w.getframerate(), sounds.RATE)
                self.assertGreater(w.getnframes() / w.getframerate(), 0.3)
        self.assertIsNone(sounds.get("nope"))


if __name__ == "__main__":
    unittest.main()
