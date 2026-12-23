import unittest
from unittest import mock

from server import bonjour
from server.app import lan_ip
from server.pairing import MAX_PENDING, MIN_GAP_S, TTL_S, Pairing, PairingError

from tests.test_server import ServerTest


class Clock:
    def __init__(self):
        self.t = 1000.0

    def __call__(self):
        return self.t


class PairingUnitTest(unittest.TestCase):
    def setUp(self):
        self.clock = Clock()
        self.seen = []
        self.p = Pairing(lambda: "T", clock=self.clock, on_request=self.seen.append)

    def test_allow_hands_over_the_token_once(self):
        r = self.p.request("bar", "10.0.0.9")
        self.assertRegex(r["code"], r"^\d{4}$")
        self.assertGreaterEqual(len(r["id"]), 20)
        self.assertEqual(self.seen[0]["code"], r["code"])
        self.assertEqual(self.p.poll(r["id"])["state"], "pending")
        self.assertEqual(self.p.pending()[0]["ip"], "10.0.0.9")
        self.assertEqual(self.p.decide(r["code"], True)["state"], "approved")
        self.assertEqual(self.p.pending(), [])
        self.assertEqual(self.p.poll(r["id"]), {"state": "approved", "token": "T"})
        with self.assertRaises(LookupError):
            self.p.poll(r["id"])  # collected; gone

    def test_deny(self):
        r = self.p.request("bar", "10.0.0.9")
        self.p.decide(r["code"], False)
        self.assertEqual(self.p.poll(r["id"]), {"state": "denied"})

    def test_unknown_ids_and_codes(self):
        with self.assertRaises(LookupError):
            self.p.poll("nope")
        with self.assertRaises(LookupError):
            self.p.poll("")
        with self.assertRaises(LookupError):
            self.p.decide("0000", True)

    def test_requests_expire(self):
        r = self.p.request("bar", "10.0.0.9")
        self.clock.t += TTL_S + 1
        with self.assertRaises(LookupError):
            self.p.poll(r["id"])
        with self.assertRaises(LookupError):
            self.p.decide(r["code"], True)

    def test_an_answer_waits_for_the_bar(self):
        r = self.p.request("bar", "10.0.0.9")
        self.clock.t += TTL_S - 5
        self.p.decide(r["code"], True)  # allowed just before it would expire
        self.clock.t += 60
        self.assertEqual(self.p.poll(r["id"])["state"], "approved")

    def test_rate_limit_and_cap(self):
        self.p.request("a", "1")
        with self.assertRaises(PairingError):
            self.p.request("b", "2")  # too soon
        for _ in range(MAX_PENDING - 1):
            self.clock.t += MIN_GAP_S
            self.p.request("c", "3")
        self.clock.t += MIN_GAP_S
        with self.assertRaises(PairingError):
            self.p.request("d", "4")  # too many waiting
        self.assertEqual(len({x["code"] for x in self.p.pending()}), MAX_PENDING)

    def test_needs_lan_mode(self):
        p = Pairing(lambda: None, clock=self.clock)
        with self.assertRaises(PairingError):
            p.request("bar", "1")


class PairingServerTest(ServerTest):
    lan = True

    def setUp(self):  # the server is shared by the tests in this class: start each with an empty list
        self.app.pairing = Pairing(lambda: self.app.token, on_request=self.app._on_pair_request)

    def net(self, method, path, body=None, token=None):
        ip = lan_ip()
        headers = {"Host": f"{ip}:{self.port}"}
        if token:
            headers["X-Deskbar-Token"] = token
        return self.req(method, path, body=body, headers=headers, host=ip)

    def test_full_flow_over_the_network(self):
        code, r = self.net("POST", "/api/pair", {"name": "Deskbar bar"})
        self.assertEqual(code, 200)
        rid, pin = r["id"], r["code"]
        self.assertEqual(self.net("GET", f"/api/pair?id={rid}")[1]["state"], "pending")
        self.assertNotIn("token", self.net("GET", f"/api/pair?id={rid}")[1])

        # the bar can't approve itself: deciding needs the token (or this Mac)
        self.assertEqual(self.net("POST", "/api/pair/decide", {"code": pin, "allow": True})[0], 401)
        self.assertEqual(self.net("GET", "/api/pair/pending")[0], 401)

        # this Mac sees it, in Settings and in the state the simulator polls
        pending = self.req("GET", "/api/pair/pending")[1]["pending"]
        self.assertEqual([p["code"] for p in pending], [pin])
        self.assertEqual(self.req("GET", "/api/state")[1]["pairing"][0]["code"], pin)
        self.assertTrue(any(a["kind"] == "pair" for a in self.req("GET", "/api/state")[1]["alerts"]))

        self.assertEqual(self.req("POST", "/api/pair/decide", {"code": pin, "allow": True})[0], 200)
        self.assertEqual(self.net("GET", f"/api/pair?id={rid}")[1], {"state": "approved", "token": "t0ken"})
        self.assertEqual(self.net("GET", f"/api/pair?id={rid}")[0], 404)
        self.assertEqual(self.net("GET", "/api/state", token="t0ken")[0], 200)

    def test_pair_requests_still_get_the_usual_checks(self):
        ip = lan_ip()
        # not JSON
        self.assertEqual(self.req("POST", "/api/pair", b"name=x", headers={"Host": f"{ip}:{self.port}",
                                  "Content-Type": "text/plain"}, host=ip)[0], 415)
        # wrong Host (DNS rebinding)
        self.assertEqual(self.req("POST", "/api/pair", {"name": "x"}, headers={"Host": f"evil.example:{self.port}"},
                                  host=ip)[0], 421)
        # another page in the browser
        self.assertEqual(self.req("POST", "/api/pair", {"name": "x"},
                                  headers={"Host": f"{ip}:{self.port}", "Origin": "http://evil.example"}, host=ip)[0], 403)
        self.assertEqual(self.net("GET", "/api/pair?id=made-up")[0], 404)
        self.assertEqual(self.net("GET", "/api/pair")[0], 404)

    def test_flooding_gets_429(self):
        self.assertEqual(self.net("POST", "/api/pair", {})[0], 200)
        self.assertEqual(self.net("POST", "/api/pair", {})[0], 429)

    def test_hello_proves_the_token_without_sending_it(self):
        import hashlib
        import hmac as hm
        ip = lan_ip()
        code, r = self.net("GET", "/api/hello?nonce=00112233445566778899aabbccddeeff")
        self.assertEqual(code, 200)
        want = hm.new(b"t0ken", f"deskbar-hello|00112233445566778899aabbccddeeff|{ip}".encode(), hashlib.sha256).hexdigest()
        self.assertEqual(r["proof"], want)
        self.assertNotIn("t0ken", str(r))
        self.assertEqual(self.net("GET", "/api/hello?nonce=short")[0], 400)
        self.assertEqual(self.net("GET", "/api/hello?nonce=" + "zz" * 10)[0], 400)
        self.assertEqual(self.net("GET", "/api/hello")[0], 400)

    def test_deciding_an_unknown_code_is_404(self):
        self.assertEqual(self.req("POST", "/api/pair/decide", {"code": "9999", "allow": True})[0], 404)


class BonjourTest(unittest.TestCase):
    def test_command_prefers_dns_sd(self):
        with mock.patch("shutil.which", side_effect=lambda n: "/usr/bin/dns-sd" if n == "dns-sd" else None):
            self.assertEqual(bonjour.command(8787, "10.0.0.2"),
                             ["/usr/bin/dns-sd", "-R", "Deskbar", "_deskbar._tcp", "local", "8787", "v=1", "ip=10.0.0.2"])

    def test_command_avahi_and_nothing(self):
        with mock.patch("shutil.which", side_effect=lambda n: "/usr/bin/avahi-publish-service" if n.startswith("avahi") else None):
            self.assertEqual(bonjour.command(9000, None)[1:], ["Deskbar", "_deskbar._tcp", "9000", "v=1"])
        with mock.patch("shutil.which", return_value=None):
            self.assertIsNone(bonjour.command(8787, "10.0.0.2"))
            self.assertFalse(bonjour.Bonjour(8787, "10.0.0.2").start())


if __name__ == "__main__":
    unittest.main()
