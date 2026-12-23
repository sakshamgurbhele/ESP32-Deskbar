#!/usr/bin/env python3
"""Add (or remove) the Claude Code hooks that drive the bar's Claude light.

    python3 hooks/install.py            # show what would change, change nothing
    python3 hooks/install.py --apply    # add the hooks to ~/.claude/settings.json
    python3 hooks/install.py --remove   # take them out again

Each hook pipes Claude Code's event JSON to the local Deskbar server with
curl. It gives up after 1 second and never fails the hook, so Claude Code
behaves the same whether or not Deskbar is running. A backup of
settings.json is written next to it before any change.
"""

from __future__ import annotations

import argparse
import json
import shutil
import sys
import time
from pathlib import Path

MARK = "deskbar-claude-light"
EVENTS = ["SessionStart", "UserPromptSubmit", "PreToolUse", "Notification", "Stop", "SubagentStop", "SessionEnd"]
TOOL_EVENTS = {"PreToolUse", "PostToolUse"}


def command(port: int) -> str:
    return (f"curl -s -m 1 -o /dev/null -H 'Content-Type: application/json' --data-binary @- "
            f"http://127.0.0.1:{port}/api/claude || true  # {MARK}")


def is_ours(hook: dict) -> bool:
    return MARK in str(hook.get("command", ""))


def strip(settings: dict) -> dict:
    hooks = settings.get("hooks") or {}
    for event in list(hooks):
        groups = []
        for group in hooks[event] or []:
            kept = [h for h in group.get("hooks") or [] if not is_ours(h)]
            if kept:
                groups.append({**group, "hooks": kept})
        if groups:
            hooks[event] = groups
        else:
            del hooks[event]
    if hooks:
        settings["hooks"] = hooks
    else:
        settings.pop("hooks", None)
    return settings


def add(settings: dict, port: int) -> dict:
    settings = strip(settings)
    hooks = settings.setdefault("hooks", {})
    for event in EVENTS:
        group: dict = {"hooks": [{"type": "command", "command": command(port), "timeout": 3}]}
        if event in TOOL_EVENTS:
            group = {"matcher": "*", **group}
        hooks.setdefault(event, []).append(group)
    return settings


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--apply", action="store_true", help="write the hooks")
    ap.add_argument("--remove", action="store_true", help="remove the hooks")
    ap.add_argument("--port", type=int, default=8787)
    ap.add_argument("--settings", type=Path, default=Path.home() / ".claude" / "settings.json")
    args = ap.parse_args()

    path: Path = args.settings
    before = json.loads(path.read_text()) if path.exists() else {}
    after = strip(json.loads(json.dumps(before))) if args.remove else add(json.loads(json.dumps(before)), args.port)

    if after == before:
        print("Nothing to change.")
        return 0
    if not (args.apply or args.remove):
        print(f"This would update {path}:\n")
        print(json.dumps(after.get("hooks", {}), indent=2))
        print("\nRun again with --apply to write it.")
        return 0

    path.parent.mkdir(parents=True, exist_ok=True)
    if path.exists():
        backup = path.with_name(f"settings.json.bak-{time.strftime('%Y%m%d-%H%M%S')}")
        shutil.copy2(path, backup)
        print(f"Backed up to {backup}")
    tmp = path.with_suffix(".json.tmp")
    tmp.write_text(json.dumps(after, indent=2) + "\n")
    tmp.replace(path)
    print("Removed the Deskbar hooks." if args.remove else
          "Added the Deskbar hooks. New Claude Code sessions will light up the bar.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
