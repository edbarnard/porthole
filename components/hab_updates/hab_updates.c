// Habitaculum: updates pulled from GitHub releases. See hab_updates.h.
#include "hab_updates.h"
#include "hab_net_fetch.h"
#include "hab_settings.h"
#include "hab_wifi.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_https_ota.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "hab_update";

ESP_EVENT_DEFINE_BASE(HAB_UPDATE_EVENT);

#define FIRST_CHECK_S 60
#define CHECK_EVERY_S (6 * 3600)
#define RETRY_S (30 * 60)
#define NIGHT_HOUR 3
#define REQ_CHECK 1u
#define REQ_INSTALL 2u

static const char REPO[] = CONFIG_HAB_UPDATE_REPO;
static const char BRANCHES[] = CONFIG_HAB_UPDATE_BRANCHES;

static char s_file[48] = "firmware.bin";
static char s_agent[48] = "hab-update";
static const char *const *s_also_accept;

static hab_update_info_t s_info;
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;
static uint32_t s_requests;  // REQ_* bits, taken by the task

bool hab_updates_project_ok(const char *name)
{
    if (strcmp(name, esp_app_get_description()->project_name) == 0) {
        return true;
    }
    for (const char *const *a = s_also_accept; a && *a; a++) {
        if (strcmp(name, *a) == 0) {
            return true;
        }
    }
    return false;
}

// --- branches

const char *hab_updates_branch_name(int i)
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

bool hab_updates_branch_valid(const char *branch)
{
    for (int i = 0; hab_updates_branch_name(i); i++) {
        if (strcmp(branch, hab_updates_branch_name(i)) == 0) {
            return true;
        }
    }
    return false;
}

// --- shared state

static void lock(void) { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }

void hab_updates_get(hab_update_info_t *out)
{
    if (!s_lock) {  // not started (no update source)
        memset(out, 0, sizeof(*out));
        out->state = HAB_UPDATE_OFF;
        return;
    }
    lock();
    *out = s_info;
    unlock();
}

static void set_state(hab_update_state_t st, const char *error)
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

void hab_updates_request(bool install)
{
    request(install ? REQ_CHECK | REQ_INSTALL : REQ_CHECK);
}

void hab_updates_configure(const char *branch, bool automatic)
{
    if (!hab_updates_branch_valid(branch)) {
        return;
    }
    hab_settings_set_str("upd_branch", branch);
    hab_settings_set_i32("upd_auto", automatic ? 1 : 0);
    if (!s_lock) {
        return;
    }
    lock();
    bool changed = strcmp(branch, s_info.branch) != 0;
    strlcpy(s_info.branch, branch, sizeof(s_info.branch));
    s_info.automatic = automatic;
    if (changed) {
        s_info.state = HAB_UPDATE_UNKNOWN;
        s_info.latest[0] = '\0';
        s_info.checked = 0;
    }
    unlock();
    if (changed) {
        request(REQ_CHECK);
    }
}

// --- events, for the app to show (e.g. a badge to tap, a progress panel)

static void post_available(bool available)
{
    esp_event_post(HAB_UPDATE_EVENT, HAB_UPDATE_EVENT_AVAILABLE, &available, sizeof(available), pdMS_TO_TICKS(100));
}

static void post_progress(int32_t id, const char *version, int pct)
{
    hab_update_progress_t p = {.percent = pct};
    strlcpy(p.version, version, sizeof(p.version));
    esp_event_post(HAB_UPDATE_EVENT, id, &p, sizeof(p), pdMS_TO_TICKS(100));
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
    set_state(HAB_UPDATE_CHECKING, NULL);

    char url[192];
    release_url(url, sizeof(url), branch, "manifest.json");
    char *body;
    int status = hab_http_get(url, s_agent, &body);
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
        set_state(HAB_UPDATE_FAILED, why);
        return false;
    }

    const char *running = esp_app_get_description()->version;
    bool available = strcmp(version, running) != 0;
    lock();
    strlcpy(s_info.latest, version, sizeof(s_info.latest));
    s_info.checked = time(NULL);
    s_info.state = available ? HAB_UPDATE_AVAILABLE : HAB_UPDATE_CURRENT;
    s_info.error[0] = '\0';
    unlock();
    ESP_LOGI(TAG, "%s has %s; running %s", branch, version, running);
    post_available(available);
    return true;
}

static void install(void)
{
    char branch[24], version[32];
    lock();
    strlcpy(branch, s_info.branch, sizeof(branch));
    strlcpy(version, s_info.latest, sizeof(version));
    s_info.state = HAB_UPDATE_INSTALLING;
    s_info.progress = 0;
    unlock();
    ESP_LOGI(TAG, "Installing %s from %s", version, branch);
    post_available(false);
    post_progress(HAB_UPDATE_EVENT_PROGRESS, version, -1);

    char url[192];
    release_url(url, sizeof(url), branch, s_file);
    esp_http_client_config_t http = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 15000,
        .user_agent = s_agent,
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
            !hab_updates_project_ok(desc.project_name)) {
            why = "Not firmware for this device";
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
            post_progress(HAB_UPDATE_EVENT_PROGRESS, version, pct);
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
            esp_event_post(HAB_UPDATE_EVENT, HAB_UPDATE_EVENT_INSTALLED, NULL, 0, pdMS_TO_TICKS(100));
            vTaskDelay(pdMS_TO_TICKS(1000));
            esp_restart();
        }
        why = "Image failed verification";
    }
    if (ota) {
        esp_https_ota_abort(ota);
    }
    ESP_LOGE(TAG, "Install failed: %s (%s)", why, esp_err_to_name(err));
    set_state(HAB_UPDATE_FAILED, why);
    post_progress(HAB_UPDATE_EVENT_FAILED, version, -1);
    post_available(true);  // keep offering it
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
        if (!hab_wifi_wait_connected(0)) {
            if (req) {
                set_state(HAB_UPDATE_FAILED, "No Wi-Fi");
            }
            continue;
        }
        if (night) {
            night_done = lt.tm_yday;
        }
        bool ok = check();
        next_check = mono_s() + (ok ? CHECK_EVERY_S : RETRY_S);
        lock();
        bool available = s_info.state == HAB_UPDATE_AVAILABLE;
        unlock();
        if (ok && available && ((req & REQ_INSTALL) || night)) {
            install();
        }
    }
}

void hab_updates_start(const hab_updates_config_t *cfg)
{
    if (cfg) {
        if (cfg->firmware_file) {
            strlcpy(s_file, cfg->firmware_file, sizeof(s_file));
        }
        if (cfg->user_agent) {
            strlcpy(s_agent, cfg->user_agent, sizeof(s_agent));
        }
        s_also_accept = cfg->also_accept;
    }
    if (!REPO[0]) {
        ESP_LOGI(TAG, "No update repository in this build; updates only by push (POST /ota)");
        return;
    }
    s_lock = xSemaphoreCreateMutex();
    char branch[24];
    hab_settings_get_str("upd_branch", branch, sizeof(branch), "");
    if (!hab_updates_branch_valid(branch)) {
        strlcpy(branch, hab_updates_branch_name(0) ? hab_updates_branch_name(0) : "main", sizeof(branch));
    }
    strlcpy(s_info.branch, branch, sizeof(s_info.branch));
    s_info.automatic = hab_settings_get_i32("upd_auto", 1) != 0;
    s_info.state = HAB_UPDATE_UNKNOWN;
    ESP_LOGI(TAG, "Following %s/%s (automatic: %s)", REPO, branch, s_info.automatic ? "yes" : "no");
    xTaskCreatePinnedToCore(update_task, "update", 8192, NULL, 3, &s_task, 0);
}
