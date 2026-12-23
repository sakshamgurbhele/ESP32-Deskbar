"""Tell the local network where Deskbar is (Bonjour / mDNS), so the bar finds it
by itself. Uses the tools the OS already has: dns-sd on macOS, avahi on Linux.
Only runs with --lan. Advertises the service name, port and this Mac's address;
nothing secret.
"""

from __future__ import annotations

import logging
import shutil
import subprocess

log = logging.getLogger("deskbar.bonjour")

SERVICE = "_deskbar._tcp"


def command(port: int, ip: str | None) -> list[str] | None:
    txt = ["v=1"] + ([f"ip={ip}"] if ip else [])
    exe = shutil.which("dns-sd")
    if exe:
        return [exe, "-R", "Deskbar", SERVICE, "local", str(port), *txt]
    exe = shutil.which("avahi-publish-service")
    if exe:
        return [exe, "Deskbar", SERVICE, str(port), *txt]
    return None


class Bonjour:
    def __init__(self, port: int, ip: str | None):
        self.port, self.ip = port, ip
        self.proc: subprocess.Popen[bytes] | None = None

    def start(self) -> bool:
        cmd = command(self.port, self.ip)
        if not cmd:
            log.info("no dns-sd or avahi here; give the bar the link by hand")
            return False
        try:
            self.proc = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                         stderr=subprocess.DEVNULL)
        except OSError as e:
            log.warning("couldn't advertise on the network: %s", e)
            return False
        return True

    def stop(self) -> None:
        if self.proc and self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=2)
            except subprocess.TimeoutExpired:
                self.proc.kill()
        self.proc = None
