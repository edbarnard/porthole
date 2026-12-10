#!/usr/bin/env bash
# Set up a new clock over USB: download the latest GitHub build of a branch (the complete
# flash image: bootloader, partition table and firmware) and write it to the board.
# Needs only Python 3 and esptool; no ESP-IDF, no build.
#
#   tools/flash.sh                    main branch, the one USB serial port found
#   tools/flash.sh beta               another branch
#   tools/flash.sh -p /dev/ttyACM0    a specific port
#   tools/flash.sh --file F.bin       write a local complete image instead of downloading
#   tools/flash.sh --dry-run          do everything except write to the board
#   tools/flash.sh --yes              don't ask before writing
#   tools/flash.sh --erase            erase the whole flash first (rarely needed)
#
# Writing the image replaces everything that matters on the board, its settings included.
# Afterwards the clock opens "Porthole-Setup-XXXX" for Wi-Fi setup, then follows the branch.
set -euo pipefail

BRANCH=main
PORT=""
ERASE=0
FILE=""
DRY=0
YES=0
while [ $# -gt 0 ]; do
    case "$1" in
        -p|--port) PORT="$2"; shift 2 ;;
        --erase) ERASE=1; shift ;;
        --file) FILE="$2"; shift 2 ;;
        --dry-run) DRY=1; shift ;;
        -y|--yes) YES=1; shift ;;
        -h|--help) sed -n '2,15p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        -*) echo "Unknown option $1 (try --help)" >&2; exit 1 ;;
        *) BRANCH="$1"; shift ;;
    esac
done

ROOT="$(cd "$(dirname "$0")/.." && pwd)"

# --- esptool: an installed one, else uvx, else a private venv in the repo (asks first)
ESPTOOL=()
find_esptool() {
    if command -v esptool >/dev/null 2>&1; then ESPTOOL=(esptool)
    elif command -v esptool.py >/dev/null 2>&1; then ESPTOOL=(esptool.py)
    elif [ -x "$ROOT/tools/.venv-flash/bin/esptool" ]; then ESPTOOL=("$ROOT/tools/.venv-flash/bin/esptool")
    elif python3 -c 'import esptool' >/dev/null 2>&1; then ESPTOOL=(python3 -m esptool)
    elif command -v uvx >/dev/null 2>&1; then ESPTOOL=(uvx esptool)
    else return 1
    fi
}
if ! find_esptool; then
    if ! command -v python3 >/dev/null 2>&1; then
        echo "Needs Python 3 (and then esptool). Install Python 3 first." >&2
        exit 1
    fi
    echo "esptool isn't installed. It can go into $ROOT/tools/.venv-flash (only used by this script)."
    read -r -p "Install it there now? [Y/n] " ok
    case "${ok:-y}" in y|Y|yes) ;; *) echo "Or install it yourself: python3 -m pip install esptool" >&2; exit 1 ;; esac
    python3 -m venv "$ROOT/tools/.venv-flash"
    "$ROOT/tools/.venv-flash/bin/python" -m pip install --quiet --upgrade pip esptool
    ESPTOOL=("$ROOT/tools/.venv-flash/bin/esptool")
fi

# --- the image
TMP=""
cleanup() { [ -n "$TMP" ] && rm -rf "$TMP"; }
trap cleanup EXIT
if [ -z "$FILE" ]; then
    # The repository this clone came from (works for forks too).
    url=$(git -C "$ROOT" remote get-url origin 2>/dev/null || true)
    REPO=$(printf '%s' "$url" | sed -E 's#^(https://github\.com/|git@github\.com:)##; s#\.git$##')
    case "$REPO" in */*) ;; *) REPO="edbarnard/porthole" ;; esac
    BASE="https://github.com/$REPO/releases/download/channel-$BRANCH"
    TMP=$(mktemp -d)
    echo "Downloading the $BRANCH build from github.com/$REPO..."
    if ! curl -fsL -o "$TMP/manifest.json" "$BASE/manifest.json"; then
        echo "No build published for branch '$BRANCH' (looked in $BASE)." >&2
        exit 1
    fi
    if ! curl -fL --progress-bar -o "$TMP/porthole-full.bin" "$BASE/porthole-full.bin"; then
        echo "The $BRANCH release has no complete image (porthole-full.bin). It is added by builds" >&2
        echo "from the current workflow: push to $BRANCH again, or use --file." >&2
        exit 1
    fi
    want=$(sed -nE 's/.*"full_sha256": *"([0-9a-f]+)".*/\1/p' "$TMP/manifest.json")
    have=$( (command -v sha256sum >/dev/null && sha256sum "$TMP/porthole-full.bin" || shasum -a 256 "$TMP/porthole-full.bin") | cut -d' ' -f1)
    if [ -n "$want" ] && [ "$want" != "$have" ]; then
        echo "Download damaged (checksum mismatch); try again." >&2
        exit 1
    fi
    version=$(sed -nE 's/.*"version": *"([^"]+)".*/\1/p' "$TMP/manifest.json")
    echo "Got Porthole $version."
    FILE="$TMP/porthole-full.bin"
    WHAT="Porthole $version ($BRANCH)"
else
    WHAT="$FILE"
fi
[ -f "$FILE" ] || { echo "No such file: $FILE" >&2; exit 1; }

# --- the port
if [ -z "$PORT" ]; then
    ports=()
    for p in /dev/cu.usbmodem* /dev/ttyACM* /dev/ttyUSB*; do
        [ -e "$p" ] && ports+=("$p")
    done
    if [ ${#ports[@]} -eq 0 ]; then
        echo "No board found. Plug it in with a USB data cable (some cables only charge)." >&2
        echo "If it still doesn't appear: hold BOOT, tap RESET, release BOOT, and run this again." >&2
        exit 1
    elif [ ${#ports[@]} -gt 1 ]; then
        echo "Several serial ports; pick one with -p:" >&2
        printf '  %s\n' "${ports[@]}" >&2
        exit 1
    fi
    PORT="${ports[0]}"
fi

# --- flash (only after a yes: whatever is on that port gets replaced)
if [ "$DRY" = 1 ]; then
    echo "Dry run: would write $WHAT to $PORT$([ "$ERASE" = 1 ] && echo ", after erasing it")."
    exit 0
fi
if [ "$YES" != 1 ]; then
    if [ ! -t 0 ]; then
        echo "Not asking without a terminal; add --yes to write $WHAT to $PORT." >&2
        exit 1
    fi
    echo "About to write $WHAT to the board on $PORT."
    echo "This replaces its firmware and settings (Wi-Fi included)."
    read -r -p "Go ahead? [y/N] " ok
    case "$ok" in y|Y|yes) ;; *) echo "Nothing written."; exit 1 ;; esac
fi
echo "Writing to the board on $PORT..."
if [ "$ERASE" = 1 ]; then
    "${ESPTOOL[@]}" --chip esp32s3 -p "$PORT" erase_flash
fi
if ! "${ESPTOOL[@]}" --chip esp32s3 -p "$PORT" -b 921600 write_flash 0x0 "$FILE"; then
    echo >&2
    echo "Flashing failed. Put the board in download mode (hold BOOT, tap RESET, release BOOT)" >&2
    echo "and run this again; afterwards press RESET to start it." >&2
    exit 1
fi
echo
echo "Done. The clock restarts and shows \"Porthole setup\": join its Wi-Fi (Porthole-Setup-XXXX)"
echo "with a phone and pick your network. If the screen stays dark, press RESET."
