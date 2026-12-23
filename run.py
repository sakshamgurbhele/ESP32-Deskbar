#!/usr/bin/env python3
"""Start the Deskbar server.

    python3 run.py              # this Mac only: http://localhost:8787
    python3 run.py --lan        # also the bar, the iPad and the Google Home
    python3 run.py --offline    # no internet feeds (UI work, demos)
"""

from __future__ import annotations

import argparse
import logging
import signal
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT))

from server import config  # noqa: E402
from server.app import Deskbar, load_or_create_token, make_server  # noqa: E402
from server.bonjour import Bonjour  # noqa: E402


def main() -> int:
    ap = argparse.ArgumentParser(description="Deskbar: data hub for the desk bar")
    ap.add_argument("--lan", action="store_true", help="listen on the local network (needs the token)")
    ap.add_argument("--port", type=int, help="port (default 8787)")
    ap.add_argument("--offline", action="store_true", help="don't fetch anything from the internet")
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()

    logging.basicConfig(level=logging.DEBUG if args.verbose else logging.INFO,
                        format="%(asctime)s %(levelname)s %(message)s", datefmt="%H:%M:%S")
    cfg = config.load(ROOT)
    if args.port:
        cfg["port"] = args.port
    token = load_or_create_token(ROOT, cfg["lan"].get("token")) if args.lan else None

    app = Deskbar(cfg, ROOT, lan=args.lan, token=token, offline=args.offline)
    host = "0.0.0.0" if args.lan else "127.0.0.1"
    try:
        srv = make_server(app, host, cfg["port"])
    except OSError as e:
        print(f"Can't listen on port {cfg['port']}: {e}. Is Deskbar already running?", file=sys.stderr)
        return 1
    app.start()

    bonjour = Bonjour(cfg["port"], app.lan_address) if args.lan else None
    print(f"Deskbar is running: http://localhost:{cfg['port']}")
    if args.lan:
        if app.lan_address:
            print(f"  On your network: http://{app.lan_address}:{cfg['port']}/?token={token}")
            print("  Open that link on the iPad.")
        else:
            print("  Couldn't find this Mac's network address; is Wi-Fi on?")
        if bonjour.start():
            print("  The bar finds this Mac by itself and shows a code: allow it in Settings.")
    print("Stop with Ctrl+C.")

    def shutdown(*_: object) -> None:
        raise KeyboardInterrupt

    signal.signal(signal.SIGTERM, shutdown)
    try:
        srv.serve_forever(poll_interval=0.5)
    except KeyboardInterrupt:
        pass
    finally:
        if bonjour:
            bonjour.stop()
        app.stop()
        srv.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
