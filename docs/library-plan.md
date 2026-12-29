# Habitaculum: reusable ESP32 display library — plan

Status: planning, December 2026. Nothing below is built yet.

## Goal

Pull the parts of Porthole that aren't clock-specific into an ESP-IDF library. It should be reusable across many ESP32 boards with screens, for HMI-style projects: wall panels, desk gadgets, handhelds. Porthole becomes the library's first user.

Scope:
- **Boards with screens:** those with **PSRAM**. Screen boards without PSRAM (e.g. the "Cheap Yellow Display" ESP32-2432S028) are out of scope for now; a reduced "lite" build may come later.
- **Screenless boards** (group D below) get Wi-Fi setup, the settings page and updates. These don't need PSRAM.

## Name

**Habitaculum**, Latin for "a little dwelling", is the root of *binnacle*: the stand on a ship that houses the compass and instruments. The library is a home for an app, with Wi-Fi, settings and updates already in place. Its Italian descendant *abitacolo* means a vehicle's cockpit.

- **Repo:** `habitaculum` (github.com/edbarnard/habitaculum, not yet created).
- **Licence:** BSD-3-Clause, "Copyright (c) 2026, Edward S. Barnard" (same as Porthole), following the same pattern as MolecularFoundry/mfid.
- **Commit email:** the work address (repo-local `user.email`); Porthole stays on the personal address.
- **Code prefix:** `hab_` for functions, types, events and Kconfig options (`hab_wifi_setup_enter()`, `hab_board_info_t`, `CONFIG_HAB_*`).
- **Component names:** `hab_<name>`, e.g. `hab_wifi_setup`, `hab_updates`.
- **Porthole** keeps its name and repo. It is the clock project and the library's first user.

## What moves into the library

| Component | Comes from | Purpose | Work needed |
|---|---|---|---|
| `hab_board` | `components/board` | One board API with a folder per board | Turn into an interface plus a board description (below). Wrap Espressif or vendor board-support packages (BSPs) where they exist |
| `hab_wifi_setup` | `main/net.c`, `main/dns_server.c` | Setup network with QR code, captive page, joining home Wi-Fi, `name.local` address (mDNS), Forget Wi-Fi | Replace direct `clock_ui_*` calls with events. Network-name and host-name prefixes become settings |
| `hab_web_settings` | `main/web.c` | Web server frame and style, built-in sections (Wi-Fi, name, updates, firmware upload, reset, battery) | Split the frame from the clock's own sections. Apps add their own sections through a register call |
| `hab_settings_store` | `main/settings.c` | Saved-settings helpers, device name, Wi-Fi details, upload token | The storage area (NVS namespace) becomes a setting. Porthole keeps `"clock"` |
| `hab_updates` | `main/ota.c`, `main/update.c` | Firmware upload, plus updates from GitHub releases with branch channels | Project and board ID checks; one file per board; power-aware install times; events for progress and the badge |
| `hab_net_fetch` | `http_get_psram` in `main/radar_fetch.c` | HTTPS download into PSRAM, following redirects | Minimal |
| `hab_timekeeping` | `main/timekeeping.c` | Internet time (SNTP), plus the board's real-time clock if it has one | Use the RTC only when present |
| `hab_screen_kit` (LVGL) | `panel.c`, `face_manager.c`, `main/display.c` | QR panel, toasts, update badge, progress, screen switching, dimming, desktop simulator | Rename "faces" to "screens". Lay out from the board description. Support touch, knob and buttons |
| templates | `.github/workflows/firmware.yml`, `tools/flash.sh`, `tools/ota.sh` | Build and release on GitHub, one-command flashing | Reusable workflow (`workflow_call`) with a build for every board; flash.sh picks the file for the board |

**Stays in Porthole:** clock faces, weather, radar, D'ni code, and the clock's own settings sections.

### Decoupling rule

Library components never call screen code directly. They post events (`esp_event`), for example:
- show the setup QR code
- phone connected
- online at this address
- update available, update progress, update failed

`hab_screen_kit` provides default handlers that draw them. An app can replace any of them.

### Screen is optional

No component except `hab_screen_kit` may depend on LVGL. A screenless build leaves out `hab_screen_kit` entirely. CI includes a screenless board to enforce this.

## Board groups

Boards are grouped by how the screen is connected. Within a group, boards mostly differ only in a settings table. We write no screen or touch drivers where the Espressif component registry already has one.

| Group | Chip | Screen chips | Typical input / power | Example boards |
|---|---|---|---|---|
| **A. RGB parallel** | ESP32-S3 | ST7701, ST7262 | Touch, mains | Waveshare ESP32-S3-Touch-LCD-2.1 (Porthole), -4, -4.3, -5, -7; Elecrow CrowPanel Advance S3; Seeed SenseCAP Indicator; Espressif ESP32-S3-LCD-EV-Board |
| **B. MIPI-DSI** | ESP32-P4, Wi-Fi from an ESP32-C6 | ILI9881C, ST7123/ST7121, JD9165, EK79007 | Touch, mains or battery | M5Stack Tab5; Waveshare ESP32-P4-WIFI6-Touch-LCD-7/8/10.1; Elecrow CrowPanel Advance P4; Guition JC1060P470; Espressif ESP32-P4-Function-EV-Board |
| **C. SPI / QSPI / i80, small** | ESP32-S3 | ST7789, GC9A01, ST77916, SH8601 (AMOLED), ILI9342 | Touch, knob or buttons, often battery | M5StickS3; M5 AtomS3R; M5 Dial; M5 CoreS3; Espressif ESP32-S3-BOX-3; LilyGO T-Display-S3 (i80) and T-Display-S3 AMOLED; Waveshare round and knob boards, ESP32-S3-LCD-1.47/1.69; M5 Cardputer |
| **D. Screenless** | ESP32-S3; possibly C3 / C6 | None | Button (usually BOOT), often an LED or RGB LED; mains | Espressif ESP32-S3-DevKitC-1 (N8 or N8R8); Seeed XIAO ESP32-S3 / C6; M5 AtomS3 Lite / Atom Lite; ESP32-C3 / C6 SuperMini |

Check before relying on any of these: PSRAM size per SKU, whether a BSP exists, and screen and touch chip revisions.

## Board description

Every board provides this. Library components read it instead of assuming hardware.

```c
typedef struct {
    const char *id;            // "waveshare_s3_lcd_2_1": stored in the firmware, checked by updates
    const char *name;          // "Waveshare ESP32-S3-Touch-LCD-2.1"
    bool     has_display;      // false for screenless boards (group D); w/h/dpi then 0
    uint16_t w, h, dpi;
    bool     round;
    uint8_t  rotation;         // default orientation
    uint8_t  size_class;       // TINY (<200 px short side), SMALL, MEDIUM, LARGE
    uint32_t inputs;           // TOUCH | ENCODER | BUTTONS | KEYBOARD
    uint32_t has;              // RTC | BATTERY | AUDIO | BUZZER | IMU | SDCARD | CAMERA | LED | RGB_LED
    uint8_t  power;            // MAINS | BATTERY
    size_t   psram_bytes;
    bool     wifi_hosted;      // Wi-Fi through a coprocessor (P4 + C6)
} hab_board_info_t;
```

Board API (sketch), shaped like Espressif's BSPs so that wrapping one stays small:

```c
esp_err_t           hab_board_init(void);
const hab_board_info_t *hab_board_info(void);
// Display boards only (has_display):
lv_display_t       *hab_board_display_start(void);   // LVGL display + input devices registered
bool                hab_board_display_lock(uint32_t timeout_ms);
void                hab_board_display_unlock(void);
void                hab_board_backlight_set(uint8_t percent);   // or AMOLED brightness command
// Optional, check hab_board_info()->has first:
esp_err_t hab_board_rtc_read(struct tm *utc, bool *valid);
esp_err_t hab_board_rtc_write(const struct tm *utc);
esp_err_t hab_board_battery(uint8_t *percent, bool *charging);
esp_err_t hab_board_power_off(void);
int       hab_board_button_count(void);
bool      hab_board_button_pressed(int index);     // raw state; also feeds LVGL keypad input on screen boards
void      hab_board_led_set(uint8_t r, uint8_t g, uint8_t b);   // single-colour LEDs: any non-zero = on
```

The board API has no LVGL types in its header for screenless builds: `hab_board_display_start` is declared only when the board has a display.

### Board folder

Each board is its own ESP-IDF component, so a project downloads only the drivers it uses:

```
boards/hab_board_<board_id>/
  CMakeLists.txt       # compiles only when CONFIG_HAB_BOARD_<ID> is selected
  idf_component.yml    # this board's dependencies (BSP, screen/touch drivers), with target rules
  Kconfig              # adds this board to the board choice
  board.c              # init: shared group code + this board's table, or a BSP wrapper
  sdkconfig.defaults   # chip, flash size, PSRAM mode, partition table
  partitions.csv       # if not shared
```

- **Choosing a board:** `tools/build.sh <board_id>` sets the chip (`idf.py set-target`) and the board's `sdkconfig.defaults`, which selects `CONFIG_HAB_BOARD_<ID>`.
- **Revision detection:** boards with several hardware revisions detect which they are at startup, inside their own folder. Example: the Tab5's ILI9881C / ST7123 / ST7121 screens, told apart by touch address and version register.

## Cross-cutting models

### Input

Every library interaction has a version for each input method:

| Interaction | Touch | Knob | Buttons |
|---|---|---|---|
| Next / previous screen | Swipe | Turn | Press A / B |
| Install update (two-step confirm) | Tap badge twice | Press twice | Press A twice |
| Enter setup / Forget Wi-Fi | Long-press | Long-press | Hold both |

Built on LVGL's pointer, encoder and keypad input types and focus groups.

### Screenless boards

**Required: a button to get back into setup.**
- Without a screen, a device that has lost its Wi-Fi, or moved to a new network, can't be reached at its settings page.
- Holding a button (usually BOOT) for about 5 s calls `hab_wifi_setup_enter()` (today's `net_enter_setup`).
- Screen boards with buttons (e.g. StickS3) use the same path.

**Setup without a QR code.**
- The setup network is open and named `<Project>-Setup-XXXX`. It's joined from the phone's Wi-Fi settings, and the captive page opens as it does today.
- The name is fixed from the board's network hardware address (MAC), so it can go on a sticker.

**Optional: LED status.**
- For boards with an LED, an optional handler file in `hab_wifi_setup` (about 50 lines) turns events into patterns:
  - setup mode: slow blink;
  - phone connected: fast blink;
  - online: steady for a few seconds, then off;
  - updating: pulse;
  - failure: red or double-blink.
- An app can replace it. A device without an LED still works: the setup network appearing, then the settings page, are the feedback.

**Updates.**
- Overnight automatic installs, or installs from the settings page.
- There's no tap-to-install, though an app may map a button press to it.

**Memory.**
- Wi-Fi setup, the settings page and updates run in internal RAM. Updates stream straight to flash.
- `hab_net_fetch` falls back to internal RAM when there's no PSRAM, with a size limit.

**Overlap with ESPHome.**
- ESPHome already covers captive Wi-Fi setup, a web page and Wi-Fi updates for screenless devices.
- This library adds updates from GitHub releases with branch channels, plain ESP-IDF code, and the same settings and update system on screen and screenless devices.

### Screen size

- `hab_screen_kit` lays out its own screens from `w`, `h`, `round`, `dpi` and `size_class`. On TINY screens the setup screen is just the QR code with the network name below.
- App screens get the same information and decide for themselves.
- On TINY screens the settings web page is the main way to configure the device.

### Power

Mains boards behave like Porthole today. Battery boards get a power profile:

- Screen off, then light or deep sleep after a timeout. Wake by button, touch or motion sensor.
- Wi-Fi only when needed: sync time, check for updates, fetch data, then disconnect.
- Overnight installs only while charging. Installs refused below a battery threshold.
- The settings page shows battery level and charging status. It is only reachable while the device is awake.

### Memory and flash

- **PSRAM:** 2â32 MB depending on the board. Large features (big image buffers, radar) can be turned off by PSRAM size.
- **Flash:** 4â16 MB, with the partition table set per board. Porthole is 1.6 MB today, so two update slots fit even on 4 MB flash.

### Updates across boards

- **Release files:** each release has one file per board, `<project>-<board_id>.bin`, listed in `manifest.json`.
- **Install check:** the board ID is stored in the firmware image. The update code refuses an image built for a different board, as it already refuses one for a different project. The chip type alone doesn't tell two S3 boards apart.
- **flash.sh** downloads the file for the given or detected board.
- **P4 boards:** the C6 Wi-Fi coprocessor runs its own firmware, which must be a compatible version. Updating it is a later step.

## Testing

- **GitHub builds every board on every push** (a build matrix).
- **The desktop simulator takes any board's size, shape and input type.** CI renders the library screens for every board into a screenshot sheet.
- **README support list in two tiers:** *tested on hardware* and *builds only*. Each board group needs at least one tested board.

## How projects use it

Each `hab_` piece is an ESP-IDF component. Projects pull them in with the **IDF Component Manager** (`idf_component.yml`), not a git submodule.

### Repo layout

```
habitaculum/
  components/
    hab_board/           # board API: header + common code
    hab_wifi_setup/  hab_web_settings/  hab_settings_store/
    hab_updates/  hab_net_fetch/  hab_timekeeping/
    hab_screen_kit/      # the only component that depends on LVGL
  boards/
    hab_board_waveshare_s3_lcd_2_1/  hab_board_m5stack_tab5/  hab_board_m5stick_s3/  ...
  examples/hello_panel/  examples/hello_headless/
  tools/  .github/workflows/
  LICENSE  NOTICE  README.md
```

Each component's `idf_component.yml` lists its own dependencies, e.g. `espressif/mdns`, `lvgl/lvgl`, or a board's BSP. The Component Manager downloads them, so projects don't list indirect dependencies.

### In a project

```yaml
# main/idf_component.yml
dependencies:
  idf: ">=5.5"
  hab_wifi_setup:
    git: https://github.com/edbarnard/habitaculum.git
    path: components/hab_wifi_setup
    version: v0.1.0
  hab_updates:
    git: https://github.com/edbarnard/habitaculum.git
    path: components/hab_updates
    version: v0.1.0
  hab_board_waveshare_s3_lcd_2_1:
    git: https://github.com/edbarnard/habitaculum.git
    path: boards/hab_board_waveshare_s3_lcd_2_1
    version: v0.1.0
```

- **Versions:** the whole repo shares one version. A tag such as `v0.1.0` covers every component. `dependencies.lock` records the exact commit.
- **Multi-board projects** (like Porthole in CI) list every board they support. Only the board selected in menuconfig compiles; the others register as empty components.
- **Downloads for unselected boards:** their dependencies are still downloaded. `rules: - if: "target == esp32p4"` skips P4-only dependencies on S3 builds.
- **Kconfig-based dependency rules:** these might avoid downloading unselected boards entirely. Check before relying on them.
- **Registry:** once published to the Espressif Component Registry, an entry shrinks to `edbarnard/hab_wifi_setup: "^0.1"`.

### Why not a git submodule

The Component Manager handles indirect dependencies (LVGL, mDNS, BSPs), fixes versions with a lock file, lets a project take only some components, needs nothing extra in CI, and moves to the registry later by changing one line. A submodule would make every project list the indirect dependencies itself.

### Working on the library and an app together

- **Check out both repos side by side** (`~/src/habitaculum`, `~/src/porthole`).
- **Point the app at the local copy:** either `override_path: ../../habitaculum/components/hab_wifi_setup` on a dependency, or `EXTRA_COMPONENT_DIRS` set in the shell. Local components take priority over downloaded ones.
- **Never commit an `override_path`.** Porthole's CI fails if one is present.

## Splitting the repos

Four stages, each checked on a real clock before the next.

### Stage 1: library components inside Porthole (`lib` branch)

- **Move the reusable code** into `components/hab_*` and `boards/hab_board_waveshare_s3_lcd_2_1`. Each is library-quality: `hab_` names, events instead of screen calls, no "Porthole" or "clock" strings, its own `idf_component.yml`, `Kconfig` and headers.
- **Porthole uses them as ordinary local components.** No git dependency yet.
- **One-way rule:** `main/` and `clock_ui` may use `hab_*`; `hab_*` never includes Porthole code. A CI check (grep on includes) enforces it.
- **Nothing changes for existing clocks:** saved settings (storage area `"clock"`), release file names and accepted project names stay the same.
- **Release and check:** merge to beta. The beta clock updates itself; check setup, Forget Wi-Fi, the settings page and both update paths. Then merge to main.

This stage has most of the risk and work, and it happens while everything is still in one repo.

### Stage 2: create `habitaculum`

- **Copy** `components/hab_*` and `boards/*` into a new `edbarnard/habitaculum` repo.
- **Add** the two examples, a licence, a README, and a workflow that builds the examples for each board.
- **Tag `v0.1.0`.** The library publishes tags, not firmware.
- **History:** start fresh, with a first commit noting "Extracted from porthole@<sha>". Porthole keeps the full history. The files were split out of `main/net.c` and others, so `git filter-repo` would carry Porthole-specific history and wouldn't trace cleanly.

### Stage 3: Porthole switches to the git dependency

- **Swap the source:** delete `components/hab_*` and `boards/` from Porthole and add git dependencies at `v0.1.0`. The code is the same, so the firmware should behave the same; that is the test.
- **Desktop simulator:** it uses plain CMake, not ESP-IDF, so it gets `hab_screen_kit` at the same tag through CMake `FetchContent`.
- **Release and check:** beta first, check on the clock, then main.

### Stage 4: working afterwards

- **Library changes go into habitaculum first.** Tag (`v0.1.1`), then update the version in Porthole's `idf_component.yml`.
- **Stays in Porthole:** faces, weather, radar, D'ni, the clock's settings sections, `hardware/`, and the clock's release channels.
- **Lives in habitaculum:** board support, setup, settings, updates, and the reusable GitHub workflow and `flash.sh` template that Porthole uses.
- **New boards** (Tab5, StickS3, ...) are added in habitaculum after stage 3. Porthole only sees them when it raises the library version.

| Stage | Where | Clocks affected |
|---|---|---|
| 1. Library components inside Porthole | Porthole `lib` → beta → main | Yes: ordinary update, same behaviour |
| 2. New repo, tag v0.1.0 | habitaculum | No |
| 3. Porthole uses git dependency | Porthole beta → main | Yes: same code, checked again |
| 4. Day-to-day | Both | Only when Porthole raises the library version |

## Steps

Steps 1–3 follow the stages in *Splitting the repos*.

1. **Separate the code inside the Porthole repo, with no behaviour change** (on a `lib` branch; stage 1).
   - Move the board-independent parts into their own components under `components/`: `hab_wifi_setup`, `hab_web_settings`, `hab_settings_store`, `hab_updates`, `hab_net_fetch`, `hab_timekeeping`.
   - Replace direct screen calls with events. No library component depends on LVGL except `hab_screen_kit`.
   - Remove "Porthole" and "clock" from library code.
   - Check on a clock: setup, settings page, both update paths.
2. **Board layer** (still inside Porthole, before the split).
   - Add `hab_board_info_t` and the board API, with the Waveshare 2.1 as the first board folder.
   - Board ID in the firmware image and in update checks; one release file per board.
   - Simulator takes board size, shape and input type.
   - Board button and LED API; button hold enters setup; optional LED status handlers.
3. **New library repo, `habitaculum`** (stages 2 and 3).
   - Move the components there, with two examples: `examples/hello_panel` (screen) and `examples/hello_headless` (screenless, e.g. ESP32-S3-DevKitC-1).
   - Add a reusable workflow that builds every board.
   - Porthole pulls the library in through `idf_component.yml` (git dependency pinned to a tag).
4. **Add board groups**, one tested board each:
   - **A:** Waveshare ESP32-S3-Touch-LCD-4.3 or -7 (rectangle, same chip as Porthole).
   - **B:** M5Stack Tab5 or a Waveshare P4 panel (Wi-Fi through the C6, MIPI-DSI, revision detection).
   - **C:** M5StickS3 (buttons, tiny screen, battery, a board with no BSP; needs an M5PM1 power-chip driver).
   - **D:** ESP32-S3-DevKitC-1 or M5 AtomS3 Lite (screenless, button and RGB LED). A no-PSRAM board (N8 DevKitC or C3/C6) to prove the internal-RAM path.

   Then other boards in each group, as *builds only* until tested.
5. **Porthole on other boards.** Faces that adapt to larger or rectangular screens. This is Porthole work, not library work.
6. **Later.** C6 coprocessor updates; a browser-based flashing page, with Improv Wi-Fi over USB so the same page also sets the Wi-Fi (useful for screenless boards); publishing to the Espressif Component Registry once the APIs settle; a no-PSRAM "lite" build.

## Open questions

- **Boards to buy first for step 4:** one each from groups A, B, C.
- **Wi-Fi setup on the P4:** does setup-network (softAP) mode work through `esp_wifi_remote`, and with which ESP-Hosted version? Must be tested on hardware.
- **Tab5 BSP:** does `espressif/m5stack_tab5` support the ST7121 revision, and does it detect the screen chip at startup?

## References

- **M5Stack Tab5:** https://docs.m5stack.com/en/core/Tab5
- **M5StickS3:** https://docs.m5stack.com/en/core/StickS3
- **ESP-IDF Wi-Fi Expansion (P4):** https://docs.espressif.com/projects/esp-idf/en/latest/esp32p4/api-guides/wifi-expansion.html
- **esp_hosted softAP example:** https://components.espressif.com/components/espressif/esp_hosted/versions/3.1.0/examples/wifi/softap/mcu_host
- **Tab5 BSP:** https://components.espressif.com/components/espressif/m5stack_tab5
- **espp Tab5 BSP (revision detection):** https://components.espressif.com/components/espp/m5stack-tab5
- **Waveshare ESP32-P4-WIFI6 panels:** https://www.waveshare.com/esp32-p4-wifi6-touch-lcd-7-8-10.1.htm
- **7-inch board comparison:** https://www.atomic14.com/esp32/boards/7-inch-displays/
- **Pinouts for 118 display boards:** https://github.com/lildev1979/esp32-display-pinouts
