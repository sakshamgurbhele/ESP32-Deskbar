#!/bin/sh
# Copy your calendar's "Secret address in iCal format", then run this.
set -- "$HOME"/.espressif/python_env/*/bin/python
[ -x "$1" ] || { echo "This needs ESP-IDF, see firmware/README.md. Without it: open the control centre, Pages, Calendar."; exit 1; }
exec "$1" -I "$(dirname "$0")/bar.py" calendar
