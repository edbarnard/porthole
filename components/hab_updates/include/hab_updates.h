// Habitaculum: firmware updates.
//
// Pulled: from the GitHub releases of CONFIG_HAB_UPDATE_REPO. A workflow builds every push to
// a branch devices can follow and publishes it as the release "channel-<branch>":
//   https://github.com/<repo>/releases/download/channel-<branch>/manifest.json
//   https://github.com/<repo>/releases/download/channel-<branch>/<firmware_file>
// The manifest's "version" (e.g. "0.10.0-beta+1a2b3c4") is compared with the running one:
// any difference is an update, so switching branches works in both directions. Checks a
// minute after starting, then every 6 hours; installs between 3 and 4 am local time if
// automatic updates are on, or when asked (hab_updates_request()). Local builds (no
// "+commit" in the version) are never replaced automatically.
//
// No signature check: the download is HTTPS to a repository fixed at build time, and
// whoever can push to that repository could also sign. The bootloader's rollback catches
// builds that don't come up (hab_updates_confirm_when_healthy()).
//
// Pushed: POST the raw .bin to hab_updates_ota_post_handler (hab_web_settings registers it
// at /ota), with the admin password in the "X-OTA-Token" header if one is set.
#pragma once

#include <stdbool.h>
#include <time.h>
#include "esp_err.h"
#include "esp_event.h"
#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *firmware_file;       // release asset to install, e.g. "porthole.bin"
    const char *user_agent;          // e.g. "porthole-update"
    const char *const *also_accept;  // other project names whose images install (e.g. old names), NULL-terminated; may be NULL
} hab_updates_config_t;

typedef enum {
    HAB_UPDATE_OFF,         // this build has no update source
    HAB_UPDATE_UNKNOWN,     // not checked yet
    HAB_UPDATE_CHECKING,
    HAB_UPDATE_CURRENT,     // running what the branch has
    HAB_UPDATE_AVAILABLE,
    HAB_UPDATE_INSTALLING,
    HAB_UPDATE_FAILED,      // last check or install failed; see error
} hab_update_state_t;

typedef struct {
    hab_update_state_t state;
    char branch[24];
    bool automatic;
    char latest[32];  // version the branch has, once checked
    time_t checked;   // last successful check; 0 = never
    int progress;     // percent, while installing
    char error[64];
} hab_update_info_t;

// --- Events (default event loop), for showing updates on the device
ESP_EVENT_DECLARE_BASE(HAB_UPDATE_EVENT);
typedef enum {
    HAB_UPDATE_EVENT_AVAILABLE,  // bool: an update is (true) or is no longer (false) available
    HAB_UPDATE_EVENT_PROGRESS,   // hab_update_progress_t: installing
    HAB_UPDATE_EVENT_INSTALLED,  // no data: installed, restarting in a second
    HAB_UPDATE_EVENT_FAILED,     // hab_update_progress_t (percent -1): the install failed
} hab_update_event_t;

typedef struct {
    char version[32];
    int percent;  // -1 = not known yet
} hab_update_progress_t;

// Starts checking (if this build has CONFIG_HAB_UPDATE_REPO). Call after hab_wifi_start().
void hab_updates_start(const hab_updates_config_t *cfg);
void hab_updates_get(hab_update_info_t *out);
bool hab_updates_branch_valid(const char *branch);
const char *hab_updates_branch_name(int i);  // i-th branch devices can follow, or NULL past the end
void hab_updates_configure(const char *branch, bool automatic);  // saves; checks again if the branch changed
void hab_updates_request(bool install);  // check now; with install, also install what's there

// Firmware from this project: the running one's name, or one of `also_accept`.
bool hab_updates_project_ok(const char *project_name);
esp_err_t hab_updates_ota_post_handler(httpd_req_t *req);
// On the first start of new firmware: mark it good once the device is on Wi-Fi or in setup
// (so the next update can still arrive), else roll back after 90 s.
void hab_updates_confirm_when_healthy(void);

#ifdef __cplusplus
}
#endif
