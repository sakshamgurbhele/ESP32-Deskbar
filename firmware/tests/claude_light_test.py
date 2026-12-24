"""The laptop's part of the Claude light, against a pretend bar, in a home folder of its own."""
import hashlib, hmac, io, json, os, shutil, socket, stat, subprocess, sys, tempfile, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "tools", "claude_light.py")
home = tempfile.mkdtemp()
os.environ["HOME"] = home
os.environ.pop("CLAUDE_PROJECT_DIR", None)
sys.path.insert(0, os.path.dirname(SRC))
sys.dont_write_bytecode = True
import claude_light as L

n = bad = 0


def check(ok, what):
    global n, bad
    n += 1
    if not ok:
        bad += 1
        print("FAIL", what)


# -- what is told -----------------------------------------------------------------
def k(name, **e):
    return L.kind_of(dict(e, hook_event_name=name))


check([k("SessionStart", source=s) for s in ("startup", "resume", "clear", "compact")] == ["S", "S", "S", None], "start")
check([k("PreToolUse", tool_name=t) for t in ("Read", "Edit", "Bash", "WebSearch", "Agent", "AskUserQuestion", "ExitPlanMode", "mcp__x__do",
                                             "mcp__Claude_Browser__navigate", "mcp__docs__firecrawl_search")] == list("rwbsaAAxus"), "tools")
check([k(x) for x in ("UserPromptSubmit", "PermissionRequest", "PostToolUse", "PostToolUseFailure", "Stop", "StopFailure", "Interrupt", "SessionEnd", "Nonsense")]
      == ["P", "A", "T", "T", "D", "O", "I", "E", None], "events")
check([k("Notification", notification_type=t) for t in ("permission_prompt", "idle_prompt", "elicitation_dialog", "auth_success")] == ["A", None, "A", None], "notifications")
check(k("StopFailure", error="rate_limit") == "F" and k("StopFailure", error="server_error") == "O", "limit reached")
check(k("SubagentStop", agent_id="x") == "E" and k("SubagentStop") is None, "helpers")
check(L.folder("/Users/me/work/site") == "site" and L.folder("/Users/me/site/.claude/worktrees/blue-cat/src") == "site" and L.folder(home) == "" and L.folder(None) == "", "folder")

# -- settings.json: added, not disturbed, and taken out again ------------------------
os.makedirs(L.HOME)
mine = {"model": "x", "hooks": {"Stop": [{"hooks": [{"type": "command", "command": "say done é"}]}], "PreToolUse": [{"matcher": "Bash", "hooks": [{"type": "command", "command": "check"}]}]}}
for start in (mine, {"modelSettings": {"a": 1}}, {"env": {"A": "1", L.DIRS: "/x/y"}}, None):
    if start is None:
        os.remove(L.SETTINGS)
    else:
        L.write(L.SETTINGS, json.dumps(start))
    L.change(True), L.change(True)
    got = json.load(open(L.SETTINGS))
    check(got["env"][L.DIRS] == ("/x/y:" if start and "env" in start else "") + L.ADDON, "the add-on, once: " + got["env"][L.DIRS])
    if start is not None:
        check(json.load(open(L.SETTINGS + ".before-deskbar")) == start, "the copy is the file from before")
    count = sum(L.ours(h) for gs in got["hooks"].values() for g in gs for h in g["hooks"])
    check(count == len(L.EVENTS), "each event once, also when set up twice")
    check(all(h.get("async") and h["timeout"] for gs in got["hooks"].values() for g in gs for h in g["hooks"] if L.ours(h)), "never waits")
    L.change(False)
    check(json.load(open(L.SETTINGS)) == (start or {}), "everything else as it was")

# -- the whole way, as Claude Code runs it --------------------------------------------
key = bytes(range(32))
os.makedirs(L.DIR, exist_ok=True)
L.write(L.KEY, key.hex())
check(stat.S_IMODE(os.stat(L.KEY).st_mode) == 0o600, "only you can read the key")
bar = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
bar.bind(("127.0.0.1", L.PORT))
bar.settimeout(5)
L.write(L.ADDR, "127.0.0.1")
seen, deaf = [], [0]
mac = lambda key, m: hmac.new(key, m, hashlib.sha256).digest()


def listen():
    while True:
        try:
            m, who = bar.recvfrom(400)
        except OSError:
            return
        prove, enc = mac(key, b"proof"), mac(key, b"scramble")
        if mac(prove, m[:-16])[:16] != m[-16:]:
            seen.append(None)
            continue
        body, nonce = m[15:-16], m[3:15]
        seen.append((bytes(a ^ b for a, b in zip(body, b"".join(mac(enc, nonce + bytes([i])) for i in range(8)))).decode(), m))
        if deaf[0]:
            deaf[0] -= 1
        else:
            bar.sendto(mac(prove, b"ack" + nonce)[:8], who)


threading.Thread(target=listen, daemon=True).start()


def run(e, raw=None):
    del seen[:]
    t = time.time()
    p = subprocess.run(["/usr/bin/python3", "-I", SRC, "hook"], input=raw if raw is not None else json.dumps(e), text=True, capture_output=True, env=dict(os.environ))
    check(p.returncode == 0 and not p.stdout and not p.stderr, "quiet: %r %r" % (p.stdout, p.stderr))
    return time.time() - t


secret = "my secret plan"
run({"hook_event_name": "UserPromptSubmit", "session_id": "s1", "cwd": "/x/site", "prompt": secret})
check(len(seen) == 1 and seen[0], "one message")
t, sid, kind, left, project = seen[0][0].split(" ", 4)
check(kind == ("P" if L.yours() else "T") and project == "site" and sid.endswith("00") and len(sid) == 8 and abs(int(t) / 1000 - time.time()) < 5, "what it says: " + seen[0][0])
check(left == "-,-", "limits not known yet")
check(b"site" not in seen[0][1] and b"secret" not in seen[0][1], "scrambled")
run({"hook_event_name": "PreToolUse", "session_id": "s1", "agent_id": "h1", "cwd": "/x/site", "tool_name": "Bash", "tool_input": {"command": secret}})
t, sid2, kind, left, project = seen[0][0].split(" ", 4)
check(kind == "b" and sid2[:6] == sid[:6] and sid2[6:] != "00" and secret not in seen[0][0], "a helper, and no command")
r5, r7 = (int(time.time()) // 60 + 120) * 60, (int(time.time()) // 60 + 1500) * 60   # in 2 hours, and tomorrow
told = [{"kind": "five_hour", "percentUsed": 56, "resetsAt": time.strftime("%Y-%m-%dT%H:%M:%S.000Z", time.gmtime(r5))}, {"kind": "seven_day", "percentUsed": 8.4, "resetsAt": time.strftime("%Y-%m-%dT%H:%M:%S+00:00", time.gmtime(r7))}]
both = "44@%d,92@%d" % (r5, r7)
del seen[:]
p = subprocess.run(["/usr/bin/python3", "-I", SRC, "limits", json.dumps(told)], capture_output=True, text=True, env=dict(os.environ))
check(p.returncode == 0 and not p.stdout + p.stderr and seen[0][0].split(" ")[2:] == ["L", both, ""], "limits: " + repr(seen))
run({"hook_event_name": "Stop", "session_id": "s1", "cwd": "/x/site"})
check(" D " + both + " site" in seen[0][0], "every message carries them: " + seen[0][0])
for used, want in ((100, "0@0,-"), (99.9, "1@0,-"), (0, "100@0,-"), (120, "0@0,-")):
    L.limits(json.dumps([{"kind": "five_hour", "percentUsed": used}]))
    check(L.read(L.LEFT) == want, "%s used: %s" % (used, L.read(L.LEFT)))
now = int(time.time())
for text, age, want in (("44@%d,92@%d" % (now + 99, now + 999), 0, None), ("44@%d,92@%d" % (now - 1, now + 999), 0, "-,92@%d" % (now + 999)),
                        ("44@%d,92@%d" % (now + 99, now + 999), 13 * 3600, "-,-"), ("100@0,-", 0, None), ("junk", 0, "-,-"), ("a@b,c", 0, "-,-"), ("", 0, "-,-")):
    L.write(L.LEFT, text)
    os.utime(L.LEFT, (now - age, now - age))
    check(L.left() == (want or text), "still true? %r, %d s old: %r" % (text, age, L.left()))
os.remove(L.LEFT)
check(L.left() == "-,-", "never told")
L.write(L.LEFT, "0@0,-")
p = subprocess.run(["/usr/bin/python3", "-I", SRC, "limits", "rubbish"], capture_output=True, text=True, env=dict(os.environ))
check(p.returncode == 0 and not p.stdout + p.stderr and L.read(L.LEFT) == "0@0,-", "rubbish changes nothing")
deaf[0] = 2
run({"hook_event_name": "Stop", "session_id": "s1", "cwd": "/x/site"})
check(len(seen) == 3 and len({m for _, m in seen}) == 1, "asks again when nothing comes back")
run(None, raw="not json")
run({"hook_event_name": "Notification", "session_id": "s1", "notification_type": "idle_prompt"})
check(not seen, "nothing to tell")
# not at home: gives up soon, and doesn't look for the bar at every message
L.socket.getaddrinfo = lambda *a, **k: (_ for _ in ()).throw(OSError())
L.write(L.ADDR, "")
check(not L.send("P", 1, "", 1) and os.path.exists(L.MISS), "not found")
looked = []
L.socket.getaddrinfo = lambda *a, **k: looked.append(1) or [(0, 0, 0, "", ("127.0.0.1", 0))]
check(not L.send("b", 1, "", 1, look=False) and not looked, "doesn't look again so soon")
check(L.send("P", 1, "", 1) and L.read(L.ADDR) == "127.0.0.1" and not os.path.exists(L.MISS), "found again")
L.write(L.KEY, "")
check(not L.send("P", 1, "", 1), "no key, no message")

# a job that runs by itself isn't you: nobody touched the laptop
L.write(L.KEY, key.hex())
L.write(L.ADDR, "127.0.0.1")
real, idle = L.subprocess.run, [0]


def ioreg(*a, **k):
    if isinstance(idle[0], Exception):
        raise idle[0]
    return subprocess.CompletedProcess(a, 0, stdout=idle[0])


L.subprocess.run = ioreg
for said, want in ((b'x "HIDIdleTime" = 135908750\n', True), (b'"HIDIdleTime" = 299000000000', True), (b'"HIDIdleTime" = 301000000000', False), (b"", True), (OSError(), True),
                   (subprocess.TimeoutExpired("ioreg", 3), True)):
    idle[0] = said
    check(L.yours() == want, "at the laptop? %r" % said)
for ns, name, want in ((1, "UserPromptSubmit", "P"), (1, "SessionStart", "S"), (10**13, "UserPromptSubmit", "T"), (10**13, "SessionStart", None), (10**13, "PermissionRequest", "A")):
    idle[0] = b'"HIDIdleTime" = %d' % ns
    del seen[:]
    sys.stdin = io.StringIO(json.dumps({"hook_event_name": name, "session_id": "s1", "cwd": "/x/site"}))
    L.hook()
    check([m[0].split(" ")[2] for m in seen] == ([want] if want else []), "%s, idle for %d ns: %r" % (name, ns, seen))
idle[0] = b'"HIDIdleTime" = 1'
for prompt, want in (("<task-notification>\n<task-id>x", "T"), ("[SYSTEM NOTIFICATION - NOT USER INPUT]\nThis is", "T"), ('<cross-session-message from="a">', "T"),
                     ('<pasted_content id="1">log</pasted_content> what is this?', "P"), ("<my-event> doesn't fire, why?", "T"), ("why does <my-event> not fire?", "P"), ("", "P")):
    del seen[:]
    sys.stdin = io.StringIO(json.dumps({"hook_event_name": "UserPromptSubmit", "session_id": "s1", "cwd": "/x/site", "prompt": prompt}))
    L.hook()
    check(len(seen) == 1 and seen[0][0].split(" ")[2] == want, "%r: %r" % (prompt, seen))
L.subprocess.run = real

# taking it all out again
L.change(True)
mod = os.path.join(L.HOME, "dev-mods", "some-chat", "deskbar-limits")
os.makedirs(mod), os.makedirs(os.path.join(L.HOME, "dev-mods", "some-chat", "another"))
p = subprocess.run(["/usr/bin/python3", "-I", SRC, "remove"], capture_output=True, text=True, env=dict(os.environ))
check(p.returncode == 0 and not os.path.exists(L.DIR) and not os.path.exists(mod) and "deskbar" not in open(L.SETTINGS).read(), "all of it is gone: " + p.stderr)
check(os.path.isdir(os.path.join(L.HOME, "dev-mods", "some-chat", "another")), "nothing else is")
shutil.rmtree(home)
print("%d checks, %d failed" % (n, bad))
sys.exit(bad != 0)
