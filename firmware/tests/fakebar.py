#!/usr/bin/env python3
"""Starts the pretend bar (fakebar.sh) and stops it again: python3 tests/fakebar.py [port]"""
import pathlib, signal, subprocess, sys
p = subprocess.Popen(["sh", str(pathlib.Path(__file__).with_name("fakebar.sh")), *sys.argv[1:]])
for s in (signal.SIGTERM, signal.SIGINT):
    signal.signal(s, lambda *_: p.terminate())
sys.exit(p.wait())
