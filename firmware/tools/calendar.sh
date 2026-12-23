#!/bin/sh
# Copy your calendar's "Secret address in iCal format", then run this.
exec "$HOME/.espressif/python_env/idf5.4_py3.12_env/bin/python" -I "$(dirname "$0")/bar.py" calendar
