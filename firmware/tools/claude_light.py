#!/usr/bin/env python3
"""The Claude light: tells the bar what Claude Code is doing on this laptop.

    claude_light.py install    set it up (the bar has to be on the USB cable for this once)
    claude_light.py remove     take it out again
    claude_light.py status     is it set up, and does the bar answer over Wi-Fi?
    claude_light.py say KIND   send one message by hand, to see how it looks
                               (hello, work, ask, done, oops, limit, end)

Claude Code runs this file by itself when something happens (its "hooks"). It sends
the bar one small scrambled message over the home Wi-Fi: working, needs you, done...,
what kind of tool is used, the name of the project's folder, and how much of your
limits is left (told by the add-on in deskbar-limits). Never what you or Claude wrote.
When the bar isn't there nothing happens and Claude isn't slowed down.
"""
import datetime
import glob
import hashlib
import hmac
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import time

HOME = os.path.expanduser("~/.claude")
DIR = os.path.join(HOME, "deskbar")
KEY, ADDR, MISS, LEFT = (os.path.join(DIR, n) for n in ("key", "address", "not-found", "limits"))
SETTINGS = os.path.join(HOME, "settings.json")
MARK = "deskbar/claude_light.py"
PORT = 8788
ADDON, DIRS = "~/.claude/deskbar/deskbar-limits", "CLAUDE_CODE_PLUGIN_DIRS"
EVENTS = ("SessionStart", "UserPromptSubmit", "PreToolUse", "PermissionRequest", "PostToolUse", "PostToolUseFailure",
          "Notification", "SubagentStop", "Stop", "StopFailure", "Interrupt", "SessionEnd")
TOOLS = {"Read": "r", "Grep": "r", "Glob": "r", "LS": "r", "NotebookRead": "r", "Edit": "w", "MultiEdit": "w", "Write": "w", "NotebookEdit": "w",
         "Bash": "b", "BashOutput": "b", "Monitor": "b", "WebFetch": "s", "WebSearch": "s", "Agent": "a", "Task": "a",
         "AskUserQuestion": "A", "ExitPlanMode": "A"}


def kind_of(e):
    """One letter for the bar (see claude.h), or None when it's nothing to tell."""
    name = e.get("hook_event_name")
    if name == "SubagentStop" and not e.get("agent_id"):
        return None
    if name == "SessionStart":
        return None if e.get("source") == "compact" else "S"
    if name == "PreToolUse":
        tool = str(e.get("tool_name", ""))
        if tool in TOOLS:
            return TOOLS[tool]
        if re.search(r"chrome|browser|computer-use", tool, re.I):
            return "u"
        return "s" if re.search(r"search|scrape|fetch|docs", tool, re.I) else "x"
    if name == "Notification":
        return "A" if e.get("notification_type") in ("permission_prompt", "elicitation_dialog", "elicitation_url_dialog", "agent_needs_input") else None
    if name == "StopFailure" and e.get("error") == "rate_limit":
        return "F"
    return {"UserPromptSubmit": "P", "PermissionRequest": "A", "PostToolUse": "T", "PostToolUseFailure": "T", "Stop": "D", "StopFailure": "O",
            "Interrupt": "I", "SubagentStop": "E", "SessionEnd": "E"}.get(name)


def folder(cwd):
    cwd = re.sub(r"/\.claude/worktrees/.*", "", cwd or "")  # a session's own copy of the project
    return "" if not cwd or cwd == os.path.expanduser("~") else os.path.basename(cwd)


def seal(key, text):
    """"DC2" bytes, the scrambled text, 16 bytes of proof. claude.c opens it."""
    mac = lambda k, m: hmac.new(k, m, hashlib.sha256).digest()
    nonce, body, enc, prove = os.urandom(12), text.encode()[:160], mac(key, b"scramble"), mac(key, b"proof")
    pad = b"".join(mac(enc, nonce + bytes([i])) for i in range(len(body) // 32 + 1))
    msg = b"DC2" + nonce + bytes(a ^ b for a, b in zip(body, pad))
    return msg + mac(prove, msg)[:16], mac(prove, b"ack" + nonce)[:8]


def read(path):
    try:
        with open(path) as f:
            return f.read().strip()
    except OSError:
        return ""


def write(path, text, mode=0o600):
    tmp = "%s.%d" % (path, os.getpid())
    with os.fdopen(os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, mode), "w") as f:
        f.write(text)
    os.replace(tmp, path)


def send(kind, session, project, t, look=True):
    """True when the bar answered."""
    try:
        key = bytes.fromhex(read(KEY))
    except ValueError:
        return False
    if len(key) != 32:
        return False
    msg, ack = seal(key, "%d %08x %s %s %s" % (t, session, kind, left(), project))
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(.4)

    def knock(ip):
        for _ in range(3):
            try:
                s.sendto(msg, (ip, PORT))
                while True:
                    if s.recv(64) == ack:
                        return True
            except OSError:  # no answer in time, or no network
                pass
        return False

    ip = read(ADDR)
    if ip and knock(ip):
        return True
    # Its address may be new. When it wasn't found a moment ago, don't look for every single message.
    try:
        lately = time.time() - os.path.getmtime(MISS) < 60
    except OSError:
        lately = False
    if lately and not look:
        return False
    try:
        new = socket.getaddrinfo("deskbar.local", None, socket.AF_INET)[0][4][0]
    except OSError:
        new = ""
    if new and knock(new):
        write(ADDR, new)
        if os.path.exists(MISS):
            os.remove(MISS)
        return True
    write(MISS, "")
    return False


def left():
    """What's left, as far as it's still true: after a reset, only the add-on knows."""
    try:
        now, told = time.time(), read(LEFT).split(",")
        old = len(told) != 2 or now - os.path.getmtime(LEFT) > 12 * 3600
        return ",".join("-" if old or 0 < int((w + "@0").split("@")[1]) <= now else w for w in (told + ["-"])[:2])
    except (OSError, ValueError):
        return "-,-"


def limits(text):
    """What the add-on tells: [{"kind": "five_hour", "percentUsed": 56, "resetsAt": "2026-12-23T04:10:00.000Z"}, ...]"""
    now = {}
    for w in json.loads(text):
        used = float(w["percentUsed"])
        n = 0 if used >= 100 else max(1, min(100, round(100 - used)))
        at = 0
        if w.get("resetsAt"):
            iso = re.sub(r"\.\d+", "", str(w["resetsAt"])).replace("Z", "+00:00")
            at = int(datetime.datetime.fromisoformat(iso).timestamp())
        now[w.get("kind")] = "%d@%d" % (n, at)
    write(LEFT, "%s,%s" % (now.get("five_hour", "-"), now.get("seven_day", "-")))
    return send("L", 0, "", int(time.time() * 1000), look=False)


# How messages begin that Claude Code writes itself, such as "a background job has finished"
AUTO = re.compile(r"\s*(\[SYSTEM NOTIFICATION|<[a-z-]+-(notification|message|event)\b)")


def yours():
    """Was this laptop's keyboard or mouse touched in the last five minutes? Claude Code
    also starts and asks things by itself, and that mustn't wake the bar at night."""
    try:
        out = subprocess.run(["/usr/sbin/ioreg", "-r", "-d", "1", "-c", "IOHIDSystem"], stdout=subprocess.PIPE, timeout=3).stdout
        idle = re.search(rb'"HIDIdleTime" = (\d+)', out)
        return not idle or int(idle.group(1)) < 300 * 10**9
    except (OSError, subprocess.SubprocessError):
        return True


def hook():
    t = int(time.time() * 1000)
    e = json.load(sys.stdin)
    kind = kind_of(e)
    if kind in ("P", "S") and (AUTO.match(str(e.get("prompt", ""))) or not yours()):
        kind = "T" if kind == "P" else None
    if kind:
        digest = lambda s: int(hashlib.sha256(str(s).encode()).hexdigest()[:6], 16)
        helper = e.get("agent_id")  # a helper Claude sent off: the same number, other last digits
        send(kind, digest(e.get("session_id")) << 8 | (digest(helper) % 255 + 1 if helper else 0), folder(os.environ.get("CLAUDE_PROJECT_DIR") or e.get("cwd")), t, look=kind in "SPAD")


# -- setting it up -------------------------------------------------------------------
def usb(line, answer):
    """One command to the bar over the cable, with ESP-IDF's Python (it has pyserial)."""
    import glob
    pys = sorted(glob.glob(os.path.expanduser("~/.espressif/python_env/*/bin/python")))
    if not pys:
        sys.exit("This needs a Mac with ESP-IDF installed, see firmware/README.md.")
    if not glob.glob("/dev/cu.usbmodem*"):
        sys.exit("Plug the bar into this Mac with its USB cable first, then run this again.")
    code = ("import sys,glob,time,serial\n"
            "line,want=sys.stdin.read().split('\\n')\n"
            "s=serial.Serial(glob.glob('/dev/cu.usbmodem*')[0],115200,timeout=.2); s.rts=False; s.dtr=False; s.reset_input_buffer()\n"
            "s.write((line+'\\n').encode()); b=''; end=time.time()+5\n"
            "while time.time()<end and want not in b: b+=s.read(4096).decode('ascii','replace')\n"
            "sys.exit(0 if want in b else 1)")
    return subprocess.run([pys[-1], "-I", "-c", code], input=line + "\n" + answer, text=True).returncode == 0


def ours(h):
    return MARK in " ".join([str(h.get("command", ""))] + [str(a) for a in h.get("args") or []])


def without(settings):
    hooks = settings.get("hooks") or {}
    for event in list(hooks):
        groups = []
        for g in hooks[event]:
            kept = [h for h in g.get("hooks") or [] if not ours(h)]
            if kept:
                groups.append(dict(g, hooks=kept))
        hooks[event] = groups
        if not groups:
            del hooks[event]
    if not hooks:
        settings.pop("hooks", None)
    env = settings.get("env") or {}
    if DIRS in env:
        dirs = [d for d in env[DIRS].split(":") if d and d != ADDON]
        env[DIRS] = ":".join(dirs)
        if not dirs:
            del env[DIRS]
        if not env:
            del settings["env"]
    return settings


def change(add):
    raw = read(SETTINGS)
    settings = without(json.loads(raw) if raw else {})
    if add:
        # /usr/bin/python3 comes with Apple's developer tools; async: Claude never waits for it
        h = {"type": "command", "command": "/usr/bin/python3", "args": ["-I", os.path.join(DIR, "claude_light.py"), "hook"], "async": True, "timeout": 10}
        for event in EVENTS:
            settings.setdefault("hooks", {}).setdefault(event, []).append({"hooks": [h]})
        env = settings.setdefault("env", {})
        env[DIRS] = ":".join([d for d in [env.get(DIRS)] if d] + [ADDON])
    if raw and not (add and MARK in raw):  # keep the file as it was before the bar
        shutil.copy2(SETTINGS, SETTINGS + ".before-deskbar" if add else SETTINGS + ".before-removing-deskbar")
    mode = os.stat(SETTINGS).st_mode & 0o777 if raw else 0o600
    write(SETTINGS, json.dumps(settings, indent=2, ensure_ascii=False) + "\n", mode)


def install():
    os.makedirs(DIR, mode=0o700, exist_ok=True)
    key = read(KEY)
    if not re.fullmatch(r"[0-9a-f]{64}", key):
        key = os.urandom(32).hex()
        write(KEY, key)
    if not usb("claude-key " + key, "CLAUDE saved"):
        sys.exit("The bar didn't take the key. Is it plugged in, with the newest software?")
    here, me = os.path.join(DIR, "claude_light.py"), os.path.abspath(__file__)
    if me != here:
        shutil.copyfile(me, here)
        addon = os.path.expanduser(ADDON)
        shutil.rmtree(addon, ignore_errors=True)
        shutil.copytree(os.path.join(os.path.dirname(me), "deskbar-limits"), addon, ignore=shutil.ignore_patterns("*.test.ts", "types", "tsconfig.json"))
    time.sleep(2)
    ok = any(send("?", 0, "", int(time.time() * 1000)) for _ in range(3))
    if not ok:
        sys.exit("The bar has the key but doesn't answer over Wi-Fi. Are both on the same Wi-Fi? Nothing was changed in Claude.")
    change(True)
    print("Done. The bar answers over Wi-Fi, and Claude Code now tells it what it's doing.")


def remove():
    change(False)
    for d in [DIR] + glob.glob(os.path.join(HOME, "dev-mods", "*", "deskbar-limits")):  # and the chat it was made in
        shutil.rmtree(d, ignore_errors=True)
    print("Removed from Claude Code. The creature on the bar carries on by itself.")


def status():
    raw = read(SETTINGS)
    n = sum(ours(h) for gs in (json.loads(raw).get("hooks") or {}).values() for g in gs for h in g.get("hooks") or []) if raw else 0
    print("Claude Code: %s" % ("set up" if n == len(EVENTS) else "not set up"))
    ok = send("?", 0, "", int(time.time() * 1000))
    print("The bar: %s" % ("answers over Wi-Fi" if ok else "doesn't answer over Wi-Fi"))
    five, week = (w.split("@")[0] + "%" if w != "-" else "not known yet" for w in left().split(","))
    print("Left of your limits: 5 hours %s, week %s" % (five, week))


if __name__ == "__main__":
    what = sys.argv[1] if len(sys.argv) > 1 else ""
    if what == "hook":
        try:
            hook()
        except Exception:  # never bother Claude with it
            pass
    elif what == "limits" and len(sys.argv) > 2:
        try:
            limits(sys.argv[2])
        except Exception:
            pass
    elif what in ("install", "remove", "status"):
        {"install": install, "remove": remove, "status": status}[what]()
    elif what == "say" and len(sys.argv) > 2:
        k = {"hello": "S", "work": "b", "ask": "A", "done": "D", "oops": "O", "limit": "F", "end": "E"}.get(sys.argv[2])
        print("sent" if k and send(k, 0x200, "a test", int(time.time() * 1000)) else "the bar didn't answer")
    else:
        print(__doc__)
