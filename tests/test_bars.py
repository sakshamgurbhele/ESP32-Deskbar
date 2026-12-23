import hashlib
import struct
import tempfile
import unittest
from pathlib import Path

from server.app import lan_ip
from server.bars import Bars, battery_percent, parse_report, read_build, wifi_quality

from tests.test_server import ServerTest

ROOT = Path(__file__).resolve().parent.parent


def fake_image(elf_sha: bytes, version: str = "1.2", project: str = "deskbar", body: bytes = b"x" * 4000) -> bytes:
    """Enough of an ESP-IDF app image for read_build: header, segment header, app description."""
    def pad(s: str, n: int) -> bytes:
        return s.encode().ljust(n, b"\0")
    desc = (struct.pack("<II", 0xABCD5432, 0) + b"\0" * 8 + pad(version, 32) + pad(project, 32)
            + pad("21:40:00", 16) + pad("Dec 22 2026", 16) + pad("v5.4.5", 32) + elf_sha.ljust(32, b"\0"))
    desc = desc.ljust(256, b"\0")
    return bytes([0xE9]) + b"\0" * 23 + b"\0" * 8 + desc + body


class Clock:
    def __init__(self):
        self.t = 5000.0

    def __call__(self):
        return self.t


class ReportTest(unittest.TestCase):
    def test_parse(self):
        r = parse_report("fw=da1c7107b6f810ad;v=1.1;bat=4.05;rssi=-55;up=3600;ota=ok;bad=00112233445566ff")
        self.assertEqual(r, {"fw": "da1c7107b6f810ad", "version": "1.1", "battery_v": 4.05, "rssi": -55,
                             "uptime_s": 3600, "ota": "ok", "bad_fw": "00112233445566ff"})

    def test_garbage_is_dropped(self):
        self.assertIsNone(parse_report(None))
        self.assertIsNone(parse_report(""))
        self.assertIsNone(parse_report("fw=<script>;bat=lots;rssi=20;v=" + "a" * 40 + ";ota=DROP TABLE"))
        self.assertEqual(parse_report("bat=3.9;junk;=;x=y"), {"battery_v": 3.9})
        self.assertEqual(parse_report("fw=" + "a" * 64), {"fw": "a" * 16})

    def test_battery_and_wifi_words(self):
        self.assertIsNone(battery_percent(None))
        self.assertIsNone(battery_percent(0.3))  # no battery
        self.assertEqual(battery_percent(3.2), 0)
        self.assertEqual(battery_percent(4.25), 100)
        self.assertEqual(battery_percent(3.8), 45)
        self.assertTrue(77 < battery_percent(4.05) < 90)
        self.assertEqual([wifi_quality(x) for x in (-50, -65, -75, -90, None)],
                         ["strong", "good", "weak", "very weak", None])


class BuildTest(unittest.TestCase):
    def test_read_fake_image(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "deskbar.bin"
            data = fake_image(bytes(range(32)))
            p.write_bytes(data)
            b = read_build(p)
            self.assertEqual(b["id"], "000102030405060708090a0b0c0d0e0f"[:16])
            self.assertEqual((b["version"], b["project"], b["built"]), ("1.2", "deskbar", "Dec 22 2026 21:40:00"))
            self.assertEqual(b["sha256"], hashlib.sha256(data).hexdigest())
            p.write_bytes(b"not an image" * 100)
            self.assertIsNone(read_build(p))
            self.assertIsNone(read_build(Path(d) / "missing.bin"))

    def test_read_the_real_build_if_there_is_one(self):
        p = ROOT / "firmware" / "build" / "deskbar.bin"
        if not p.exists():
            self.skipTest("firmware not built")
        b = read_build(p)
        self.assertEqual(b["project"], "deskbar")
        self.assertRegex(b["id"], r"^[0-9a-f]{16}$")

    def test_other_projects_are_never_offered(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "deskbar.bin"
            p.write_bytes(fake_image(b"\x11" * 32, project="something-else"))
            bars = Bars(p)
            self.assertIsNone(bars.build())
            with self.assertRaises(ValueError):
                bars.action("install")


class InstallTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.path = Path(self.tmp.name) / "deskbar.bin"
        self.path.write_bytes(fake_image(b"\xaa" * 32))
        self.clock = Clock()
        self.bars = Bars(self.path, clock=self.clock)
        self.new = "aa" * 8
        self.old = {"fw": "bb" * 8, "battery_v": 4.0, "rssi": -58}

    def tearDown(self):
        self.tmp.cleanup()

    def test_offer_until_the_bar_runs_it(self):
        self.bars.seen("10.0.0.5", self.old)
        self.assertIsNone(self.bars.offer(self.old))  # nothing asked for yet
        self.assertEqual(self.bars.action("install")["pending"], self.new)
        offer = self.bars.offer(self.old)
        self.assertEqual(offer["install"], self.new)
        self.assertEqual(offer["size"], self.path.stat().st_size)
        self.assertEqual(self.bars.firmware(self.new), self.path.read_bytes())
        self.assertIsNone(self.bars.firmware("cc" * 8))  # not the current build

        updated = {**self.old, "fw": self.new}
        self.bars.seen("10.0.0.5", updated)
        self.assertIsNone(self.bars.pending())
        self.assertIsNone(self.bars.offer(updated))
        self.assertEqual(self.bars.bars()[0]["fw"], self.new)

    def test_a_build_the_bar_rejected_is_not_offered_again(self):
        self.bars.action("install")
        self.assertIsNone(self.bars.offer({**self.old, "bad_fw": self.new, "ota": "rolled_back"}))

    def test_cancel_and_expiry(self):
        self.bars.action("install")
        self.bars.action("cancel")
        self.assertIsNone(self.bars.offer(self.old))
        self.bars.action("install")
        self.clock.t += 1801
        self.assertIsNone(self.bars.offer(self.old))
        with self.assertRaises(ValueError):
            self.bars.action("reboot")

    def test_a_new_build_replaces_the_offer(self):
        self.bars.action("install")
        self.path.write_bytes(fake_image(b"\xcc" * 32, body=b"y" * 5000))
        self.assertIsNone(self.bars.offer(self.old))  # the build it offered is gone: install again
        self.assertIsNone(self.bars.firmware(self.new))

    def test_bars_list(self):
        self.bars.seen("10.0.0.5", self.old)
        self.clock.t += 45
        b = self.bars.bars()[0]
        self.assertEqual((b["battery_pct"], b["wifi"], b["last_seen_s"], b["online"]), (77, "strong", 45, False))
        self.clock.t += 25 * 3600
        self.assertEqual(self.bars.bars(), [])


class BarsServerTest(ServerTest):
    lan = True

    def setUp(self):
        build = Path(self.tmp.name) / "firmware" / "build"
        build.mkdir(parents=True, exist_ok=True)
        (build / "deskbar.bin").write_bytes(fake_image(b"\xaa" * 32))
        self.app.bars = Bars(build / "deskbar.bin")

    def net(self, method, path, body=None, token="t0ken", extra=None):
        ip = lan_ip()
        headers = {"Host": f"{ip}:{self.port}", **(extra or {})}
        if token:
            headers["X-Deskbar-Token"] = token
        return self.req(method, path, body=body, headers=headers, host=ip)

    def test_reports_and_install(self):
        report = {"X-Deskbar-Bar": "fw=" + "bb" * 8 + ";v=1.1;bat=3.95;rssi=-66;up=10"}
        code, state = self.net("GET", "/api/state", extra=report)
        self.assertEqual(code, 200)
        self.assertIsNone(state["firmware"])
        bars = self.req("GET", "/api/bars")[1]
        self.assertEqual(bars["bars"][0]["wifi"], "good")
        self.assertEqual(bars["build"]["id"], "aa" * 8)

        self.assertEqual(self.req("POST", "/api/firmware", {"action": "install"})[0], 200)
        offer = self.net("GET", "/api/state", extra=report)[1]["firmware"]
        self.assertEqual(offer["install"], "aa" * 8)
        code, data = self.net("GET", f"/api/firmware.bin?id={offer['install']}")
        self.assertEqual(code, 200)
        self.assertEqual(hashlib.sha256(data).hexdigest(), offer["sha256"])
        self.assertEqual(self.net("GET", "/api/firmware.bin?id=" + "cc" * 8)[0], 409)
        # a state poll without the report header (the simulator) never gets the offer
        self.assertIsNone(self.net("GET", "/api/state")[1]["firmware"])

    def test_needs_the_token(self):
        self.assertEqual(self.net("GET", "/api/bars", token=None)[0], 401)
        self.assertEqual(self.net("GET", "/api/firmware.bin?id=" + "aa" * 8, token=None)[0], 401)
        self.assertEqual(self.net("POST", "/api/firmware", {"action": "install"}, token=None)[0], 401)

    def test_bad_action(self):
        self.assertEqual(self.req("POST", "/api/firmware", {"action": "explode"})[0], 400)


if __name__ == "__main__":
    unittest.main()
