# Porthole

Firmware for a round desk clock with swappable faces on the
[Waveshare ESP32-S3-Touch-LCD-2.1](https://docs.waveshare.com/ESP32-S3-Touch-LCD-2.1)
(480×480 round IPS, ESP32-S3R8, 16 MB flash, 8 MB PSRAM).

**Stack:** ESP-IDF 5.5 · LVGL 9.5 via `esp_lvgl_port` · NTP plus the onboard RTC ·
Wi-Fi updates (OTA) with automatic rollback · a desktop simulator for designing faces.

## Faces

![The fourteen faces](docs/screenshots/all-faces.png)

Swipe left or right to switch faces. From the top left: analog, seven-segment, Earth time in
D'Ni numerals, true D'Ni time, Earth time with seconds in D'Ni numerals, a flight radar, a
classic Mac desktop with a dogcow wandering along the bottom, a snowy Christmas tree
with twinkling lights and a countdown to Christmas, today's phase of the Moon, a
starship console with a stardate, a weather forecast, the sun's day in two
versions (a curve of its height through the day, and a 24-hour dial of today's sky), and
today's date in the Maya calendars.
These are simulator screenshots; [`docs/screenshots/`](docs/screenshots/) has each face on its own.

## Layout

```
main/                 firmware app: boot, LVGL glue, the clock's settings and its parts of the
                      web page, showing setup and updates on screen (screens.c). Wi-Fi and
                      setup, settings storage, the web page, updates and time come from
                      Habitaculum (github.com/edbarnard/habitaculum), pinned in
                      main/idf_component.yml, as is the board hardware (screen, touch,
                      RTC, backlight: Habitaculum's hab_board_waveshare_s3_lcd_2_1)
components/clock_ui/  the faces: pure LVGL, shared by the firmware and the simulator
  src/face_manager.c    list of faces, swipe to switch, 1 s / 33 ms update timer
  src/faces/*.c         one file per face (face_radar.c is a flight radar, not a clock;
                        face_mac.c draws pixel art into a canvas; face_xmas.c draws its
                        scene once into a canvas and animates snow over it; face_moon.c
                        renders the lit Moon from a generated surface map; face_weather.c
                        draws its icons from circles and lines)
sim/                  SDL desktop simulator (same LVGL version and fonts)
tools/ota.sh          push a build to the clock over Wi-Fi
tools/flash.sh        set up a new board over USB from the latest GitHub build
.github/workflows/    GitHub build that publishes firmware for clocks to pull
partitions.csv        2 × 4 MB app slots (OTA), 7 MB "assets" partition (LittleFS, not used yet)
```

## One-time setup

The toolchain (ESP-IDF v5.5.6) is installed at `~/esp/esp-idf`, and its compilers are in
`~/.espressif`. CMake and Ninja come from Homebrew. ESP-IDF's Python environment is
`~/esp/idf5.5-venv`, built from uv's Python 3.13, so it doesn't depend on which `python3`
comes first on your PATH (Conda or otherwise). To load ESP-IDF in a shell:

```sh
alias get_idf='export IDF_PYTHON_ENV_PATH=$HOME/esp/idf5.5-venv && . $HOME/esp/esp-idf/export.sh'
get_idf
```

To recreate the Python environment, e.g. after upgrading ESP-IDF:

```sh
rm -rf ~/esp/idf5.5-venv && mkdir ~/esp/idf5.5-venv
IDF_PYTHON_ENV_PATH=~/esp/idf5.5-venv PATH="$(dirname "$(uv python find 3.13)"):$PATH" \
    ~/esp/esp-idf/install.sh esp32s3
```

If `idf.py build` complains that the project was configured with a different Python, run
`idf.py fullclean` once.

The firmware has no Wi-Fi, location or password built in, so one build works for any clock.
Build-time defaults (host name, default time zone) can go in an untracked
`sdkconfig.defaults.local`; see `sdkconfig.defaults.local.example`. Delete `sdkconfig` after
changing it, because defaults only apply when `sdkconfig` is regenerated.

## Set up a new board (no ESP-IDF needed)

With just a clone of this repository, Python 3 and a USB data cable:

```sh
tools/flash.sh            # latest main build; or: tools/flash.sh beta
```

It downloads the branch's complete image (`porthole-full.bin`: bootloader, partition table
and firmware) from the GitHub release, checks it, and writes it to the board with esptool.
If esptool isn't installed it offers to put it in `tools/.venv-flash` (only this script uses
it). Before writing it shows what goes to which port and asks; writing replaces the
board's firmware and settings. `-p PORT` picks the serial port, `--file F.bin` writes a local
complete image, `--dry-run` stops before writing and `--yes` skips the question. The clock
then starts Wi-Fi setup and from then on follows that branch.

## Build and flash (USB)

```sh
idf.py build
idf.py -p /dev/cu.usbmodem* flash monitor      # Ctrl-] quits the monitor
```

If flashing can't connect: hold **BOOT**, tap **RESET**, release BOOT, then try again.
After a flash in download mode, press RESET to start the firmware.

## First start and settings

A clock with no saved Wi-Fi opens an open network called `Porthole-Setup-XXXX` and shows a QR
code for it. Join it with a phone; the setup page should pop up by itself (otherwise open
`http://192.168.4.1`). Pick your network, enter its password, and optionally set the time zone,
location (for the radar and weather), a name and an admin password. The clock tries the Wi-Fi
password before saving it and shows its address when it connects, then restarts.

Each clock has a network name: `porthole-XXXX` by default (the same four characters as its
setup network), or whatever you set under **Clock name**, e.g. `kitchen`. Afterwards the
settings page is at `http://<name>.local/`, e.g. `http://porthole-a53c.local/`; the clock
shows the address (and its IP, for networks where `.local` doesn't work) when it connects
and while you hold the screen. It asks for the admin password if one
is set (any user name), and you can remove the password there. Saved passwords are never
shown. The page also has a factory reset, and **Forget Wi-Fi**: it erases only the saved
network and restarts into setup, as a new clock does. Use it to set a clock up for someone
else: choose faces, location and so on, then forget your Wi-Fi; the owner joins
`Porthole-Setup-XXXX` and picks theirs, keeping everything else.

Under **Faces** you choose which faces swiping goes through, in what order, and which face
to show after a restart (by default, the one that was showing). Saving faces applies at once,
without a restart.

To get back into setup, for example on a new network or after forgetting the admin password,
**hold a finger still on the screen for 8 s** (or hold BOOT, on the back). A countdown shows
from 2 s in; lifting or sliding your finger cancels it. Setup entered this way gives up after 15 minutes and restarts.
The clock never opens setup by itself just because the router is down; it keeps retrying.

Everything is stored in NVS (namespace `clock`), as are the last face and the radar range.

## Update over Wi-Fi

`http://<name>.local/status` returns JSON with the firmware version. To push a new build:

```sh
idf.py build && tools/ota.sh kitchen.local     # or the clock's IP address
```

The admin password is optional. Without one, anyone on your network can change the settings
and push firmware. With one, `ota.sh` asks for it (or reads `$CLOCK_ADMIN_PASSWORD`).

The image goes into the inactive app slot and the clock reboots into it. The new firmware
only keeps itself if, within 90 s, it reconnects to Wi-Fi or reaches setup mode. If it crashes
or can't get there, the bootloader goes back to the previous version, so a bad build can't
leave the clock unreachable.

## Updates from GitHub

[`.github/workflows/firmware.yml`](.github/workflows/firmware.yml) builds every push to `main`
or `beta` and publishes it as the release `channel-main` or `channel-beta` (`porthole.bin` and a
`manifest.json`). The repository has to be public, so clocks can download without a token.
These builds have the repository built in and a version like `0.10.0-beta+1a2b3c4`.

A clock running such a build checks its branch a minute after connecting and then every 6
hours. Any version different from its own counts as an update, so switching from `beta` back
to `main` works too. When one is there:

- a small **Update available: tap** button appears at the bottom of the screen; tap it, then
  tap again to install;
- the settings page's **Updates** section shows it, with **Install now**;
- if **Install updates automatically at night** is ticked (the default), the clock installs it
  between 3 and 4 am.

Choose the branch in the same section. Rollback works as for pushed updates. There is no
signature check: downloads are HTTPS from the repository fixed in the build, so guarding the
GitHub account (two-factor login, nobody else pushing to these branches) is what protects the
clocks.

Local builds have no repository built in and only update by push. A local build pushed to a
clock that follows a branch stays until you install the branch's build yourself: automatic
updates skip versions without a `+commit`. To add a branch, list it in the workflow and in
`CONFIG_HAB_UPDATE_BRANCHES`.

## Simulator

```sh
cmake -S sim -B sim/build -G Ninja && cmake --build sim/build
sim/build/porthole_sim                          # drag left/right to switch faces
sim/build/porthole_sim --face 1 --start 23:59:50 --speed 10
sim/build/porthole_sim --face 0 --screenshot analog.ppm
sim/build/porthole_sim --face 8 --date 2026-12-24      # any date, e.g. to check the Moon
```

`sim/build` sits inside the Dropbox folder. To stop Dropbox syncing it, build somewhere
else (`-B ~/tmp/clock-sim`) or exclude it with `xattr -w com.dropbox.ignored 1 sim/build`.
The same applies to `build/` and `managed_components/`.

## Flight radar face

The radar face shows live air traffic around a fixed point, using the free
[adsb.fi open data API](https://github.com/adsbfi/opendata) (no key; about 1 request/s allowed).
The clock polls every 5 s, and only while that face is on screen. Between polls it moves each
aircraft along its track. Set the center on the settings page; that position is sent to
adsb.fi with every request. Without one, the face shows no traffic.

Swipe up for a wider range and down to zoom in (15/30/60/120/240 km to the outer ring). Colour shows
altitude (amber low, through green, to cyan and violet high). The nearest 8 aircraft get a
callsign tag. Aircraft just outside the range appear as dots on the rim, and aircraft on the
ground are hidden. The simulator feeds the face with made-up traffic.

## Weather face

The weather face shows the current conditions, the next 24 hours (temperature curve, chance
of rain as bars, night shaded) and the next four days, from the free
[Open-Meteo](https://open-meteo.com) API (no key). It uses the location from the settings
page, rounded to about 100 m, and fetches only while the face is on screen, at most every
15 minutes. Choose Celsius or Fahrenheit under **Location** on the settings page. The
simulator feeds the face with a made-up forecast.

## Solar faces

Two faces follow the sun through the day at your location (from the settings page).

- **Solar** draws the sun's height as a curve across the face: above the horizon line from
  sunrise to sunset, below it at night, past dashed lines at the twilight depths. The sun rides
  the curve, and the sky takes the colour of its height.
- **Solar dial** is a 24-hour dial with noon at the top and midnight at the bottom, coloured
  by today's sky at each hour: a daylight wedge (blue at noon, gold towards sunrise and sunset)
  and darker wedges for the twilights and night, with lines from the rim to the center at
  sunrise, sunset and each twilight. The sun travels round its path, bright while it is up and
  faint below the horizon. A translucent sub-dial sits opposite the sun and counts down to the
  next sunrise or sunset. It has hour, minute and second hands, or, with **Solar dial center:
  Digital** (24- or 12-hour) in the Faces block of the settings page, the time in figures
  inside a ring of 60 second ticks that fill as the minute goes by.

<img src="docs/screenshots/13-solar-dial.png" width="240" alt="Solar dial with hands">
<img src="docs/screenshots/13-solar-dial-digital.png" width="240" alt="Solar dial, digital center">

The digital face also names the phase of the day: daylight (golden hour when the sun is low),
then civil, nautical and astronomical twilight (the sun's center 0–6°, 6–12° and 12–18° below
the horizon), then night. Both work the sun out on the clock from the date and location, with
no network needed. Without a location they guess from the time zone (the digital face says so).

## Maya calendar face

Today's date in the Maya calendars, with the time. The outer ring holds the 20 day signs of
the 260-day Tzolk'in in their fixed order (Imix at the top), and the inner ring its numbers
1-13 in bar-and-dot; today's sign and number are lit, and each steps on one place a day, so
the two drift apart and come back together every 260 days. In the middle: the month sign
and day of the 365-day Haab', the Calendar Round in words ("3 Imix 14 K'ank'in"), the time
as bar-and-dot numerals with digits below, and the Long Count with the Lord of the Night
(G1-G9).

Dates use the Goodman-Martinez-Thompson correlation (584283), so 21 December 2012 is
13.0.0.0.0 4 Ajaw 3 K'ank'in. The day changes at local midnight. The signs are simplified
line drawings made for this face, not copies of carved glyphs.

<img src="docs/screenshots/14-maya.png" width="240" alt="Maya calendar face">

## Adding a face

1. Copy `components/clock_ui/src/faces/face_analog.c` to `face_<name>.c`.
2. Give it a `name` (a short id stored in settings; don't rename it later) and a `title` for
   the settings page. Implement `create`, `update`, `destroy`, and choose `period_ms`
   (33 for smooth motion, 1000 if it only changes once a second).
3. Add `&face_<name>` to the list in `face_manager.c`.

Faces that draw their own graphics should copy `face_analog.c`'s pattern: draw everything in
one `LV_EVENT_DRAW_MAIN` callback, and on each tick invalidate only the areas that changed.
LVGL then redraws just those regions, which keeps animation smooth on the ESP32.

## Hardware notes

- The panel is set up once over 3-wire SPI (GPIO 1/2, with CS on IO-expander EXIO3) and
  then driven over the 16-bit RGB bus. Two PSRAM frame buffers are swapped on vsync, so the
  picture doesn't tear.
- IO expander (TCA9554 at 0x20): EXIO1 = LCD reset, EXIO2 = touch reset,
  EXIO3 = LCD CS, EXIO8 = buzzer.
- The I2C bus is SDA 15 / SCL 7, with touch (CST820) at 0x15, RTC (PCF85063) at 0x51 and
  IMU (QMI8658) at 0x6B. The backlight is PWM on GPIO 6.
- The RTC stores UTC and keeps time while unplugged only if a backup cell is fitted.

## License

BSD 3-Clause. See [LICENSE](LICENSE).
