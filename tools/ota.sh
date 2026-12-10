#!/usr/bin/env bash
# Push a firmware build to a clock over Wi-Fi.
#   tools/ota.sh host [path/to/porthole.bin]
# host: the clock's name.local (e.g. kitchen.local or porthole-a53c.local) or its IP address,
# as shown on its screen when it connects. $PORTHOLE_HOST is used when none is given.
# If the clock has an admin password (set on its settings page), it comes from
# $CLOCK_ADMIN_PASSWORD or is asked for.
set -euo pipefail
cd "$(dirname "$0")/.."

HOST="${1:-${PORTHOLE_HOST:-}}"
if [[ -z "$HOST" ]]; then
    echo "Which clock? tools/ota.sh <name>.local (or its IP address) [firmware.bin]" >&2
    echo "The clock shows both when it connects, and while you hold the screen." >&2
    exit 1
fi
BIN="${2:-build/porthole.bin}"

if [[ ! -f "$BIN" ]]; then
    echo "No firmware at $BIN; run 'idf.py build' first" >&2
    exit 1
fi
STATUS="$(curl -fsS --max-time 10 "http://$HOST/status" || echo 'unreachable')"
echo "Device now runs: $STATUS"

PASSWORD="${CLOCK_ADMIN_PASSWORD:-}"
# Ask unless the clock says it has no password (when unreachable, ask to be safe).
if [[ -z "$PASSWORD" && "$STATUS" != *'"admin":false'* ]]; then
    read -rsp "Admin password for $HOST (Enter if none): " PASSWORD
    echo
fi
echo "Uploading $BIN ($(wc -c < "$BIN" | tr -d ' ') bytes) to $HOST ..."
# The password goes in a header file on stdin, so it doesn't show up in `ps`.
printf 'X-OTA-Token: %s\n' "$PASSWORD" |
    curl -sS --fail-with-body --max-time 120 -H @- --data-binary @"$BIN" "http://$HOST/ota" ||
    { echo >&2; echo "Upload refused or failed (the clock's reason is above)." >&2; exit 1; }
