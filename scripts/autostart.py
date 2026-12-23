#!/usr/bin/env python3
"""Start Deskbar when you log in to the Mac (a launchd LaunchAgent).

    python3 scripts/autostart.py             # show the plist, change nothing
    python3 scripts/autostart.py --install   # install and start it (with --lan)
    python3 scripts/autostart.py --remove    # stop it and remove it
    python3 scripts/autostart.py --status

Logs go to ~/Library/Logs/deskbar.log. The first time it talks to the Google
Home, macOS may ask whether Python can find devices on your local network:
allow it, or the Music screen and chimes won't work.

macOS also guards the Documents folder from background programs. If the log
says "Operation not permitted", either move the deskbar folder out of
Documents (for example to ~/deskbar) and run --install again, or allow Python
in System Settings > Privacy & Security > Files and Folders.
"""

from __future__ import annotations

import argparse
import os
import plistlib
import subprocess
import sys
from pathlib import Path

LABEL = "com.deskbar.server"
ROOT = Path(__file__).resolve().parent.parent
PLIST = Path.home() / "Library" / "LaunchAgents" / f"{LABEL}.plist"
LOG = Path.home() / "Library" / "Logs" / "deskbar.log"


def plist(lan: bool) -> bytes:
    args = [sys.executable, str(ROOT / "run.py")] + (["--lan"] if lan else [])
    return plistlib.dumps({
        "Label": LABEL,
        "ProgramArguments": args,
        "WorkingDirectory": str(ROOT),
        "RunAtLoad": True,
        "KeepAlive": {"SuccessfulExit": False},   # restart after a crash, not after you stop it
        "ThrottleInterval": 30,
        "StandardOutPath": str(LOG),
        "StandardErrorPath": str(LOG),
        "ProcessType": "Background",
    })


def launchctl(*args: str) -> subprocess.CompletedProcess:
    return subprocess.run(["launchctl", *args], capture_output=True, text=True)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    g = ap.add_mutually_exclusive_group()
    g.add_argument("--install", action="store_true")
    g.add_argument("--remove", action="store_true")
    g.add_argument("--status", action="store_true")
    ap.add_argument("--local-only", action="store_true", help="don't listen on the network (no bar, iPad or chimes)")
    args = ap.parse_args()
    domain = f"gui/{os.getuid()}"

    if args.status:
        r = launchctl("print", f"{domain}/{LABEL}")
        print("running" if r.returncode == 0 and "state = running" in r.stdout else
              "installed, not running" if PLIST.exists() else "not installed")
        return 0
    if args.remove:
        launchctl("bootout", f"{domain}/{LABEL}")
        if PLIST.exists():
            PLIST.unlink()
        print("Deskbar won't start at login any more.")
        return 0

    data = plist(lan=not args.local_only)
    if not args.install:
        print(f"This would write {PLIST}:\n")
        print(data.decode())
        print("Run again with --install to set it up.")
        return 0

    PLIST.parent.mkdir(parents=True, exist_ok=True)
    LOG.parent.mkdir(parents=True, exist_ok=True)
    launchctl("bootout", f"{domain}/{LABEL}")  # replace an older copy
    PLIST.write_bytes(data)
    r = launchctl("bootstrap", domain, str(PLIST))
    if r.returncode != 0:
        print(f"launchctl refused: {r.stderr.strip() or r.stdout.strip()}", file=sys.stderr)
        return 1
    print(f"Deskbar will now start at login. Logs: {LOG}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
