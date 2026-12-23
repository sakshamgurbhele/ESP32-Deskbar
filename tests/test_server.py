import http.client
import json
import os
import socket
import tempfile
import threading
import unittest
from pathlib import Path

from server import config
from server.app import Deskbar, lan_ip, make_server

ROOT = Path(__file__).resolve().parent.parent
HOOKS = ROOT / "hooks" / "install.py"


class ServerTest(unittest.TestCase):
    lan = False

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        root = Path(cls.tmp.name)
        os.symlink(ROOT / "web", root / "web")
        (root / "secret.txt").write_text("nope")
        cfg = config.load(root)
        cfg["port"] = 0
        cls.app = Deskbar(cfg, root, lan=cls.lan, token="t0ken" if cls.lan else None, offline=True)
        host = "0.0.0.0" if cls.lan else "127.0.0.1"
        cls.srv = make_server(cls.app, host, 0)
        cls.port = cls.srv.server_address[1]
        cls.app.cfg["port"] = cls.port
        threading.Thread(target=cls.srv.serve_forever, daemon=True).start()

    @classmethod
    def tearDownClass(cls):
        cls.srv.shutdown()
        cls.srv.server_close()
        cls.app.stop()
        cls.tmp.cleanup()

    def req(self, method, path, body=None, headers=None, host="127.0.0.1"):
        conn = http.client.HTTPConnection(host, self.port, timeout=5)
        hdrs = {"Host": f"localhost:{self.port}"}
        hdrs.update(headers or {})
        data = body if isinstance(body, (bytes, type(None))) else json.dumps(body).encode()
        if data is not None and "Content-Type" not in hdrs:
            hdrs["Content-Type"] = "application/json"
        conn.request(method, path, body=data, headers=hdrs)
        res = conn.getresponse()
        raw = res.read()
        conn.close()
        try:
            return res.status, json.loads(raw)
        except ValueError:
            return res.status, raw


class LocalServerTest(ServerTest):
    def test_state_shape(self):
        status, st = self.req("GET", "/api/state")
        self.assertEqual(status, 200)
        for key in ("claude", "timer", "pet", "football", "planes", "weather", "calendar", "speaker", "alerts", "config"):
            self.assertIn(key, st)
        self.assertEqual(st["calendar"]["data"]["configured"], False)
        self.assertNotIn("lan", st["config"])  # private bits stay on the server

    def test_settings_roundtrip(self):
        status, v = self.req("GET", "/api/settings")
        self.assertEqual(status, 200)
        self.assertIn("choices", v)
        status, r = self.req("POST", "/api/settings", {"pet": {"kind": "dog", "name": "Rex"}})
        self.assertEqual((status, r["settings"]["pet"]), (200, {"kind": "dog", "name": "Rex"}))
        status, r = self.req("POST", "/api/settings", {"lan": {"token": "x"}})
        self.assertEqual(status, 400)
        status, r = self.req("POST", "/api/settings", {"screens": ["home"]}, headers={"Origin": "https://evil.example"})
        self.assertEqual(status, 403)

    def test_search_needs_two_letters(self):
        status, r = self.req("GET", "/api/search/teams?q=a")
        self.assertEqual((status, r), (200, {"results": []}))

    def test_claude_hook_roundtrip(self):
        status, s = self.req("POST", "/api/claude", {"hook_event_name": "UserPromptSubmit", "session_id": "x", "cwd": "/p/deskbar"})
        self.assertEqual((status, s["state"]), (200, "working"))
        status, s = self.req("POST", "/api/claude", {"hook_event_name": "Notification", "session_id": "x", "message": "Allow Bash?"})
        self.assertEqual(s["state"], "needs_you")
        _, st = self.req("GET", "/api/state")
        self.assertIn("claude_needs_you", [a["kind"] for a in st["alerts"]])
        self.req("POST", "/api/claude", {"hook_event_name": "SessionEnd", "session_id": "x"})

    def test_timer_and_pet(self):
        status, t = self.req("POST", "/api/timer", {"action": "start", "minutes": 1})
        self.assertEqual((status, t["phase"], t["left_s"]), (200, "work", 60))
        self.req("POST", "/api/timer", {"action": "reset"})
        status, p = self.req("POST", "/api/pet", {"action": "pet"})
        self.assertEqual((status, p["mood"]), (200, "love"))
        status, err = self.req("POST", "/api/pet", {"action": "teleport"})
        self.assertEqual(status, 400)

    def test_rejects_non_json_posts(self):
        status, _ = self.req("POST", "/api/timer", b'{"action":"start"}', {"Content-Type": "text/plain"})
        self.assertEqual(status, 415)

    def test_rejects_cross_origin(self):
        status, _ = self.req("POST", "/api/timer", {"action": "start"}, {"Origin": "https://evil.example"})
        self.assertEqual(status, 403)

    def test_rejects_foreign_host_header(self):
        status, _ = self.req("GET", "/api/state", headers={"Host": "evil.example:80"})
        self.assertEqual(status, 421)

    def test_static_files_and_traversal(self):
        status, body = self.req("GET", "/")
        self.assertEqual(status, 200)
        self.assertIn(b"Deskbar", body)
        for path in ("/../secret.txt", "/%2e%2e/secret.txt", "/web/../secret.txt", "/..%2fsecret.txt"):
            status, _ = self.req("GET", path)
            self.assertEqual(status, 404, path)

    def test_sounds(self):
        status, body = self.req("GET", "/sounds/goal.wav")
        self.assertEqual(status, 200)
        self.assertEqual(body[:4], b"RIFF")
        status, _ = self.req("GET", "/sounds/nope.wav")
        self.assertEqual(status, 404)

    def test_body_limits(self):
        status, _ = self.req("POST", "/api/alert", b"x" * (70 * 1024))
        self.assertEqual(status, 413)
        status, _ = self.req("POST", "/api/alert", b"[1,2]")
        self.assertEqual(status, 400)
        status, _ = self.req("POST", "/api/nope", {})
        self.assertEqual(status, 404)

    def test_speaker_errors_are_502_not_crashes(self):
        self.app.speaker.host = None
        self.app.speaker.cfg["host"] = ""
        self.app.speaker._discover = lambda: []
        status, err = self.req("POST", "/api/speaker", {"action": "pause"})
        self.assertEqual(status, 502)
        self.assertIn("speaker", err["error"])


@unittest.skipUnless(lan_ip(), "needs a network address")
class LanServerTest(ServerTest):
    lan = True

    def lan_req(self, path, token=None):
        ip = lan_ip()
        headers = {"Host": f"{ip}:{self.port}"}
        if token:
            headers["X-Deskbar-Token"] = token
        return self.req("GET", path, headers=headers, host=ip)

    def test_lan_clients_need_the_token(self):
        self.assertEqual(self.lan_req("/api/state")[0], 401)
        self.assertEqual(self.lan_req("/api/state", token="wrong")[0], 401)
        self.assertEqual(self.lan_req("/api/state", token="t0ken")[0], 200)
        self.assertEqual(self.lan_req(f"/api/health?token=t0ken")[0], 200)
        self.assertEqual(self.lan_req("/api/settings")[0], 401)
        self.assertEqual(self.lan_req("/api/settings", token="t0ken")[0], 200)

    def test_speaker_can_fetch_sounds_without_token(self):
        self.assertEqual(self.lan_req("/sounds/focus.wav")[0], 200)

    def test_chimes_enabled_in_lan_mode(self):
        self.assertTrue(self.app.speaker.chimes_status()["enabled"])


class HookInstallerTest(unittest.TestCase):
    def test_add_is_idempotent_and_remove_restores(self):
        import importlib.util
        spec = importlib.util.spec_from_file_location("install_hooks", HOOKS)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        original = {"model": "x", "hooks": {"Stop": [{"hooks": [{"type": "command", "command": "say done"}]}]}}
        added = mod.add(json.loads(json.dumps(original)), 8787)
        again = mod.add(json.loads(json.dumps(added)), 8787)
        self.assertEqual(added, again)
        self.assertEqual(len(added["hooks"]["Stop"]), 2)  # the user's own hook is kept
        self.assertEqual(added["hooks"]["PreToolUse"][0]["matcher"], "*")
        self.assertEqual(mod.strip(added), original)


if __name__ == "__main__":
    unittest.main()
