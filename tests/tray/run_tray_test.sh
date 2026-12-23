#!/bin/sh
# Runs test_tray against mock_host.py inside a private D-Bus session. Usage: run_tray_test.sh <test_tray> <mock_host.py>
set -u
PY=""
for p in python3 python3.12 /usr/bin/python3.12 /usr/bin/python3; do
  if command -v "$p" >/dev/null 2>&1 && "$p" -c "import dbus, dbus.mainloop.glib; from gi.repository import GLib" >/dev/null 2>&1; then PY="$p"; break; fi
done
if [ -z "$PY" ]; then echo "SKIP: python3 with dbus-python and PyGObject not found"; exit 77; fi
command -v dbus-run-session >/dev/null 2>&1 || { echo "SKIP: dbus-run-session not found"; exit 77; }
exec dbus-run-session -- sh -c "
  \"$PY\" -u \"$2\" > host.log 2>&1 & HOST=\$!
  for i in 1 2 3 4 5 6 7 8 9 10; do grep -q READY host.log 2>/dev/null && break; sleep 0.2; done
  \"$1\"; C=\$?
  wait \$HOST; H=\$?
  cat host.log
  [ \$C -eq 0 ] && [ \$H -eq 0 ]"
