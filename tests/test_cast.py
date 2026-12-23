import json
import socket
import struct
import threading
import unittest

from server import cast


def frame_reader(sock):
    buf = b""

    def read(n):
        nonlocal buf
        while len(buf) < n:
            chunk = sock.recv(65536)
            if not chunk:
                raise EOFError
            buf += chunk
        out, buf = buf[:n], buf[n:]
        return out

    def next_msg():
        (length,) = struct.unpack(">I", read(4))
        msg = cast.decode_message(read(length))
        msg["data"] = json.loads(msg["payload"])
        return msg

    return next_msg


class FakeDevice(threading.Thread):
    """Answers like a Google Home: PINGs first, then the real reply."""

    def __init__(self, sock, receiver_status, media_status=None):
        super().__init__(daemon=True)
        self.sock = sock
        self.receiver_status = receiver_status
        self.media_status = media_status
        self.seen = []
        self.pongs = 0

    def send(self, ns, payload, src="receiver-0", dst=cast.SENDER):
        self.sock.sendall(cast.encode_message(src, dst, ns, json.dumps(payload)))

    def run(self):
        nxt = frame_reader(self.sock)
        try:
            while True:
                msg = nxt()
                self.seen.append(msg)
                data = msg["data"]
                if msg["namespace"] == cast.NS_HEARTBEAT and data.get("type") == "PONG":
                    self.pongs += 1
                elif data.get("type") == "GET_STATUS" and msg["namespace"] == cast.NS_RECEIVER:
                    self.send(cast.NS_HEARTBEAT, {"type": "PING"})
                    self.send(cast.NS_RECEIVER, {"type": "RECEIVER_STATUS", "requestId": 0, "status": {}}, )
                    self.send(cast.NS_RECEIVER, {"type": "RECEIVER_STATUS", "requestId": data["requestId"],
                                                 "status": self.receiver_status})
                elif data.get("type") == "GET_STATUS" and msg["namespace"] == cast.NS_MEDIA:
                    self.send(cast.NS_MEDIA, {"type": "MEDIA_STATUS", "requestId": data["requestId"],
                                              "status": [self.media_status] if self.media_status else []},
                              src=msg["dest"])
                elif data.get("type") == "PAUSE":
                    st = dict(self.media_status, playerState="PAUSED")
                    self.send(cast.NS_MEDIA, {"type": "MEDIA_STATUS", "requestId": data["requestId"], "status": [st]},
                              src=msg["dest"])
        except (EOFError, OSError):
            pass


RECEIVER = {
    "volume": {"level": 0.3, "muted": False},
    "applications": [{
        "appId": "CC32E753", "displayName": "Spotify", "statusText": "Casting: Old title",
        "transportId": "web-7", "namespaces": [{"name": cast.NS_MEDIA}],
    }],
}
MEDIA = {
    "mediaSessionId": 4, "playerState": "PLAYING", "currentTime": 52.9, "supportedMediaCommands": 0xFF,
    "media": {"duration": 261, "metadata": {"title": "Song", "artist": "Singer", "albumName": "Album",
                                            "images": [{"url": "https://i.scdn.co/image/ab67616d0000b273abc"}]}},
}


class ProtobufTest(unittest.TestCase):
    def test_roundtrip(self):
        raw = cast.encode_message("sender-0", "receiver-0", cast.NS_RECEIVER, '{"type":"GET_STATUS"}')
        (length,) = struct.unpack(">I", raw[:4])
        self.assertEqual(length, len(raw) - 4)
        msg = cast.decode_message(raw[4:])
        self.assertEqual(msg["source"], "sender-0")
        self.assertEqual(msg["dest"], "receiver-0")
        self.assertEqual(msg["namespace"], cast.NS_RECEIVER)
        self.assertEqual(json.loads(msg["payload"]), {"type": "GET_STATUS"})

    def test_long_payload_uses_multibyte_varint(self):
        payload = json.dumps({"x": "y" * 5000})
        msg = cast.decode_message(cast.encode_message("a", "b", "c", payload)[4:])
        self.assertEqual(msg["payload"], payload)

    def test_truncated(self):
        raw = cast.encode_message("a", "b", "c", "{}")[4:]
        with self.assertRaises(ValueError):
            cast.decode_message(raw[:-1])


class ConnectionTest(unittest.TestCase):
    def connect(self, media=MEDIA):
        a, b = socket.socketpair()
        dev = FakeDevice(b, RECEIVER, media)
        dev.start()
        conn = cast.CastConnection("fake", timeout=2)
        conn._sock = a  # skip TLS: same framing over a plain socket
        conn._connect_to(cast.RECEIVER)
        self.addCleanup(a.close)
        self.addCleanup(b.close)
        return conn, dev

    def test_status_skips_pings_and_broadcasts(self):
        conn, dev = self.connect()
        status = conn.receiver_status()
        self.assertEqual(status["applications"][0]["displayName"], "Spotify")
        media = conn.media_status("web-7")
        self.assertEqual(media["media"]["metadata"]["title"], "Song")
        summary = cast.summarize(status, media)
        self.assertEqual(summary["title"], "Song")
        self.assertEqual(summary["artist"], "Singer")
        self.assertEqual(summary["volume"], 0.3)
        self.assertTrue(summary["can_skip"])
        # the device's PING was answered
        self.assertGreaterEqual(dev.pongs + sum(1 for m in dev.seen if m["data"].get("type") == "PONG"), 1)
        # we connected to the app's transport before asking it
        connects = [m["dest"] for m in dev.seen if m["data"].get("type") == "CONNECT"]
        self.assertEqual(connects, ["receiver-0", "web-7"])

    def test_media_command(self):
        conn, _ = self.connect()
        st = conn.media_command("web-7", 4, "PAUSE")
        self.assertEqual(st["playerState"], "PAUSED")


class SummaryTest(unittest.TestCase):
    def test_bluetooth_title_is_not_repeated(self):
        receiver = {"volume": {"level": 0.69}, "applications": [{"appId": "89EA58C1", "displayName": "Bluetooth Audio",
                                                                  "statusText": "Bluetooth Audio", "transportId": "t"}]}
        media = {"playerState": "PLAYING", "media": {"metadata": {"title": "Bluetooth Audio"}}, "supportedMediaCommands": 49}
        s = cast.summarize(receiver, media)
        self.assertEqual(s["app"], "Bluetooth Audio")
        self.assertIsNone(s["title"])
        self.assertFalse(s["can_skip"])

    def test_idle_screen(self):
        receiver = {"volume": {"level": 0.5}, "applications": [{"appId": cast.BACKDROP_APP, "isIdleScreen": True}]}
        s = cast.summarize(receiver, None)
        self.assertIsNone(s["app"])
        self.assertEqual(s["state"], "IDLE")

    def test_status_text_fallback(self):
        receiver = {"applications": [{"appId": "X", "displayName": "YouTube Music", "statusText": "Casting: A song"}]}
        s = cast.summarize(receiver, None)
        self.assertEqual(s["title"], "A song")
        self.assertEqual(s["state"], "PLAYING")


class DiscoveryParseTest(unittest.TestCase):
    def test_dnssd_lookup(self):
        text = (
            "Lookup Google-Home-Mini-abc._googlecast._tcp.local.\n"
            "20:05:38.664  Google-Home-Mini-abc._googlecast._tcp.local. can be reached at abc-1.local.:8009 (interface 11)\n"
            " id=abc cd=777 rm= ve=05 md=Google\\ Home\\ Mini ic=/setup/icon.png fn=Kitchen\\ speaker ca=199172 st=1\n"
        )
        dev = cast.parse_dnssd_lookup(text)
        self.assertEqual(dev["target"], "abc-1.local")
        self.assertEqual(dev["port"], "8009")
        self.assertEqual(dev["name"], "Kitchen speaker")
        self.assertEqual(dev["model"], "Google Home Mini")
        self.assertEqual(dev["id"], "abc")


if __name__ == "__main__":
    unittest.main()
