#!/usr/bin/env bash
# Push a firmware build to the clock over Wi-Fi.
#   tools/ota.sh [host] [path/to/clock.bin]
# Token: $CLOCK_OTA_TOKEN, or CONFIG_CLOCK_OTA_TOKEN from sdkconfig.
set -euo pipefail
cd "$(dirname "$0")/.."

HOST="${1:-clock.local}"
BIN="${2:-build/clock.bin}"
TOKEN="${CLOCK_OTA_TOKEN:-$(sed -n 's/^CONFIG_CLOCK_OTA_TOKEN="\(.*\)"$/\1/p' sdkconfig 2>/dev/null || true)}"

if [[ -z "$TOKEN" ]]; then
    echo "No OTA token: set CONFIG_CLOCK_OTA_TOKEN (sdkconfig.defaults.local) or CLOCK_OTA_TOKEN" >&2
    exit 1
fi
if [[ ! -f "$BIN" ]]; then
    echo "No firmware at $BIN; run 'idf.py build' first" >&2
    exit 1
fi

echo "Device now runs: $(curl -fsS --max-time 5 "http://$HOST/" || echo 'unreachable')"
echo "Uploading $BIN ($(wc -c < "$BIN" | tr -d ' ') bytes) to $HOST ..."
curl -fsS --max-time 120 -H "X-OTA-Token: $TOKEN" --data-binary @"$BIN" "http://$HOST/ota"
