#!/usr/bin/env bash
# Push a firmware build to the clock over Wi-Fi.
#   tools/ota.sh [host] [path/to/clock.bin]
# Needs the clock's admin password (set on its settings page): from $CLOCK_ADMIN_PASSWORD,
# or asked for.
set -euo pipefail
cd "$(dirname "$0")/.."

HOST="${1:-clock.local}"
BIN="${2:-build/clock.bin}"

if [[ ! -f "$BIN" ]]; then
    echo "No firmware at $BIN; run 'idf.py build' first" >&2
    exit 1
fi
PASSWORD="${CLOCK_ADMIN_PASSWORD:-}"
if [[ -z "$PASSWORD" ]]; then
    read -rsp "Admin password for $HOST: " PASSWORD
    echo
fi

echo "Device now runs: $(curl -fsS --max-time 5 "http://$HOST/status" || echo 'unreachable')"
echo "Uploading $BIN ($(wc -c < "$BIN" | tr -d ' ') bytes) to $HOST ..."
# The password goes in a header file on stdin, so it doesn't show up in `ps`.
printf 'X-OTA-Token: %s\n' "$PASSWORD" |
    curl -fsS --max-time 120 -H @- --data-binary @"$BIN" "http://$HOST/ota"
