// Pull updates from GitHub. .github/workflows/firmware.yml builds every push to a branch
// clocks can follow and publishes it as the release "channel-<branch>":
//   https://github.com/<repo>/releases/download/channel-<branch>/manifest.json
//   https://github.com/<repo>/releases/download/channel-<branch>/clock.bin
// The manifest's "version" (e.g. "0.10.0-beta+1a2b3c4") is compared with the running
// one: any difference is an update, so switching branches works in both directions.
//
// Checks a minute after connecting and then every 6 hours. If automatic updates are on,
// installs between 3 and 4 am local time; otherwise (or sooner) a tap on the clock or the
// settings page installs. Local builds (no "+commit" in the version) are never replaced
// automatically, so a development build pushed with tools/ota.sh stays put overnight.
//
// No signature check: the download is HTTPS to a repository fixed at build time, and
// whoever can push to that repository could also sign. The bootloader's rollback (see
// ota.c) catches builds that don't come up.
#include "app.h"
#include "clock_ui.h"

#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_https_ota.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "update";

#define FIRST_CHECK_S 60
#define CHECK_EVERY_S (6 * 3600)
#define RETRY_S (30 * 60)
#define NIGHT_HOUR 3
#define REQ_CHECK 1u
#define REQ_INSTALL 2u

static const char REPO[] = CONFIG_CLOCK_UPDATE_REPO;
static const char BRANCHES[] = CONFIG_CLOCK_UPDATE_BRANCHES;

static update_info_t s_info;
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;
static uint32_t s_requests;  // REQ_* bits, taken by the task

// --- branches

const char *update_branch_name(int i)
{
    static char names[8][24];
    static int count = -1;
    if (count < 0) {
        count = 0;
        const char *p = BRANCHES;
        while (*p && count < 8) {
            size_t n = strcspn(p, ",");
            if (n > 0 && n < sizeof(names[0])) {
                memcpy(names[count], p, n);
                names[count][n] = '\0';
                count++;
            }
            p += n;
            p += *p == ',';
        }
    }
    return i >= 0 && i < count ? names[i] : NULL;
}

bool update_branch_valid(const char *branch)
{
    for (int i = 0; update_branch_name(i); i++) {
        if (strcmp(branch, update_branch_name(i)) == 0) {
            return true;
        }
    }
    return false;
}

// --- shared state

static void lock(void) { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }

void update_get(update_info_t *out)
{
    if (!s_lock) {  // not started (no update source)
        memset(out, 0, sizeof(*out));
        out->state = UPDATE_OFF;
        return;
    }
    lock();
    *out = s_info;
    unlock();
}

static void set_state(update_state_t st, const char *error)
{
    lock();
    s_info.state = st;
    strlcpy(s_info.error, error ? error : "", sizeof(s_info.error));
    unlock();
}

static void request(uint32_t bits)
{
    if (!s_task) {
        return;
    }
    __atomic_fetch_or(&s_requests, bits, __ATOMIC_SEQ_CST);
    xTaskNotifyGive(s_task);
}

void update_request(bool install)
{
    request(install ? REQ_CHECK | REQ_INSTALL : REQ_CHECK);
}

void update_configure(const char *branch, bool automatic)
{
    if (!update_branch_valid(branch)) {
        return;
    }
    settings_set_update_branch(branch);
    settings_set_update_auto(automatic);
    if (!s_lock) {
        return;
    }
    lock();
    bool changed = strcmp(branch, s_info.branch) != 0;
    strlcpy(s_info.branch, branch, sizeof(s_info.branch));
    s_info.automatic = automatic;
    if (changed) {
        s_info.state = UPDATE_UNKNOWN;
        s_info.latest[0] = '\0';
        s_info.checked = 0;
    }
    unlock();
    if (changed) {
        request(REQ_CHECK);
    }
}

// --- on the clock's screen (the badge's tap runs in the LVGL task: just ask the task)

static void badge_tapped(void)
{
    update_request(true);
}

static void show_badge(bool available)
{
    lvgl_port_lock(0);
    clock_ui_set_update_badge(available ? "Update available: tap" : NULL, badge_tapped);
    lvgl_port_unlock();
}

static void show_progress(const char *version, int pct)
{
    char text[96];
    if (pct < 0) {
        snprintf(text, sizeof(text), "Downloading\n%s", version);
    } else {
        snprintf(text, sizeof(text), "Downloading\n%s\n\n%d%%", version, pct);
    }
    lvgl_port_lock(0);
    clock_ui_show_panel("Updating", NULL, text);
    lvgl_port_unlock();
}

// --- check and install

static void release_url(char *out, size_t len, const char *branch, const char *file)
{
    snprintf(out, len, "https://github.com/%s/releases/download/channel-%s/%s", REPO, branch, file);
}

// Fetch the manifest. Returns true and updates s_info if the check worked.
static bool check(void)
{
    char branch[24];
    lock();
    strlcpy(branch, s_info.branch, sizeof(branch));
    unlock();
    set_state(UPDATE_CHECKING, NULL);

    char url[192];
    release_url(url, sizeof(url), branch, "manifest.json");
    char *body;
    int status = http_get_psram(url, "esp32-clock-update", &body);
    char version[32] = "";
    if (status == 200 && body) {
        cJSON *root = cJSON_Parse(body);
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(root, "version");
        if (cJSON_IsString(v)) {
            strlcpy(version, v->valuestring, sizeof(version));
        }
        cJSON_Delete(root);
    }
    free(body);

    if (!version[0]) {
        char why[64];
        if (status < 0) {
            snprintf(why, sizeof(why), "No connection to GitHub");
        } else if (status == 404) {
            snprintf(why, sizeof(why), "No build published for %s yet", branch);
        } else if (status != 200) {
            snprintf(why, sizeof(why), "GitHub answered HTTP %d", status);
        } else {
            snprintf(why, sizeof(why), "Unreadable manifest");
        }
        ESP_LOGW(TAG, "Check failed: %s", why);
        set_state(UPDATE_FAILED, why);
        return false;
    }

    const char *running = esp_app_get_description()->version;
    bool available = strcmp(version, running) != 0;
    lock();
    strlcpy(s_info.latest, version, sizeof(s_info.latest));
    s_info.checked = time(NULL);
    s_info.state = available ? UPDATE_AVAILABLE : UPDATE_CURRENT;
    s_info.error[0] = '\0';
    unlock();
    ESP_LOGI(TAG, "%s has %s; running %s", branch, version, running);
    show_badge(available);
    return true;
}

static void install(void)
{
    char branch[24], version[32];
    lock();
    strlcpy(branch, s_info.branch, sizeof(branch));
    strlcpy(version, s_info.latest, sizeof(version));
    s_info.state = UPDATE_INSTALLING;
    s_info.progress = 0;
    unlock();
    ESP_LOGI(TAG, "Installing %s from %s", version, branch);
    show_badge(false);
    show_progress(version, -1);

    char url[192];
    release_url(url, sizeof(url), branch, "clock.bin");
    esp_http_client_config_t http = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 15000,
        .user_agent = "esp32-clock-update",
        .buffer_size = 4096,
        .buffer_size_tx = 2048,  // the redirect to GitHub's file server is a very long URL
        .keep_alive_enable = true,
    };
    esp_https_ota_config_t cfg = {.http_config = &http};
    esp_https_ota_handle_t ota = NULL;
    const char *why = NULL;
    esp_err_t err = esp_https_ota_begin(&cfg, &ota);
    if (err != ESP_OK) {
        why = "Download failed";
    } else {
        esp_app_desc_t desc;
        if (esp_https_ota_get_img_desc(ota, &desc) != ESP_OK ||
            strcmp(desc.project_name, esp_app_get_description()->project_name) != 0) {
            why = "Not firmware for this clock";
        }
    }
    int shown = -1;
    while (!why) {
        err = esp_https_ota_perform(ota);
        int size = esp_https_ota_get_image_size(ota);
        int pct = size > 0 ? (int)(100LL * esp_https_ota_get_image_len_read(ota) / size) : -1;
        if (pct >= 0 && pct / 5 != shown / 5) {  // redraw every 5 %
            shown = pct;
            lock();
            s_info.progress = pct;
            unlock();
            show_progress(version, pct);
        }
        if (err == ESP_ERR_HTTPS_OTA_IN_PROGRESS) {
            continue;
        }
        if (err != ESP_OK || !esp_https_ota_is_complete_data_received(ota)) {
            why = "Download interrupted";
        }
        break;
    }
    if (!why) {
        err = esp_https_ota_finish(ota);  // verifies the image and sets it to boot
        ota = NULL;
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "Installed %s; restarting", version);
            lvgl_port_lock(0);
            clock_ui_show_panel("Updating", NULL, "Installed.\nRestarting...");
            lvgl_port_unlock();
            vTaskDelay(pdMS_TO_TICKS(1000));
            esp_restart();
        }
        why = "Image failed verification";
    }
    if (ota) {
        esp_https_ota_abort(ota);
    }
    ESP_LOGE(TAG, "Install failed: %s (%s)", why, esp_err_to_name(err));
    set_state(UPDATE_FAILED, why);
    lvgl_port_lock(0);
    clock_ui_hide_panel();
    clock_ui_show_toast("Update failed", 5000);
    lvgl_port_unlock();
    show_badge(true);  // keep offering it
}

static int64_t mono_s(void)
{
    return esp_timer_get_time() / 1000000;
}

static void update_task(void *arg)
{
    (void)arg;
    const bool local_build = strchr(esp_app_get_description()->version, '+') == NULL;
    int64_t next_check = mono_s() + FIRST_CHECK_S;
    int night_done = -1;  // tm_yday of the last overnight attempt
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(30000));
        uint32_t req = __atomic_exchange_n(&s_requests, 0, __ATOMIC_SEQ_CST);

        time_t now = time(NULL);
        struct tm lt;
        localtime_r(&now, &lt);
        lock();
        bool automatic = s_info.automatic;
        unlock();
        bool night = automatic && !local_build && now > 1700000000 && lt.tm_hour == NIGHT_HOUR &&
                     lt.tm_yday != night_done;
        if (!req && !night && mono_s() < next_check) {
            continue;
        }
        if (!net_wait_connected(0)) {
            if (req) {
                set_state(UPDATE_FAILED, "No Wi-Fi");
            }
            continue;
        }
        if (night) {
            night_done = lt.tm_yday;
        }
        bool ok = check();
        next_check = mono_s() + (ok ? CHECK_EVERY_S : RETRY_S);
        lock();
        bool available = s_info.state == UPDATE_AVAILABLE;
        unlock();
        if (ok && available && ((req & REQ_INSTALL) || night)) {
            install();
        }
    }
}

void update_start(void)
{
    if (!REPO[0]) {
        ESP_LOGI(TAG, "No update repository in this build; updates only by push (tools/ota.sh)");
        return;
    }
    s_lock = xSemaphoreCreateMutex();
    char branch[24];
    settings_get_update_branch(branch, sizeof(branch));
    if (!update_branch_valid(branch)) {
        strlcpy(branch, update_branch_name(0) ? update_branch_name(0) : "main", sizeof(branch));
    }
    strlcpy(s_info.branch, branch, sizeof(s_info.branch));
    s_info.automatic = settings_get_update_auto();
    s_info.state = UPDATE_UNKNOWN;
    ESP_LOGI(TAG, "Following %s/%s (automatic: %s)", REPO, branch, s_info.automatic ? "yes" : "no");
    xTaskCreatePinnedToCore(update_task, "update", 8192, NULL, 3, &s_task, 0);
}
