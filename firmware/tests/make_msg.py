"""Writes messages for host_test.c, made by the laptop's own script, so both sides speak the same language."""
import importlib.util, sys
from pathlib import Path

spec = importlib.util.spec_from_file_location("claude_light", Path(__file__).parent.parent / "tools/claude_light.py")
light = importlib.util.module_from_spec(spec)
spec.loader.exec_module(light)
out = b""
for i, project in enumerate(["deskbar", "Café fermé 2", "", "a-very-long-folder-name-that-never-ends-" * 3]):
    limits = ["-,-", "44@1766463000,100@0", "-,7@1766900000", "-,-"][i]
    msg, ack = light.seal(bytes(range(32)), "%d %08x %s %s %s" % (1766500000123, 0xabcdef00 + i, "w", limits, project))
    out += bytes([len(msg)]) + msg + ack
(Path(sys.argv[1]) / "claude.msg").write_bytes(out)
