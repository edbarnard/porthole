// Persistent settings in NVS (namespace "clock"). Nothing personal is compiled into the
// firmware: Wi-Fi, time zone, radar location and the admin password are entered on the
// clock's web page and kept here. NVS survives firmware updates; a factory reset or
// `idf.py erase-flash` clears it.
#include "app.h"
#include "clock_ui.h"

#include <string.h>
#include "esp_log.h"
#include "esp_random.h"
#include "mbedtls/sha256.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "settings";
static const char *NS = "clock";

#define SALT_LEN 16
#define HASH_LEN 32

void settings_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS layout changed; erasing");
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

static void get_str(nvs_handle_t h, const char *key, char *out, size_t len, const char *fallback)
{
    size_t n = len;
    if (nvs_get_str(h, key, out, &n) != ESP_OK) {
        strlcpy(out, fallback, len);
    }
}

void settings_load(clock_config_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    strlcpy(cfg->tz, CONFIG_CLOCK_TIMEZONE, sizeof(cfg->tz));
    strlcpy(cfg->units, "C", sizeof(cfg->units));
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) {
        return;  // nothing saved yet
    }
    get_str(h, "ssid", cfg->ssid, sizeof(cfg->ssid), "");
    get_str(h, "pass", cfg->pass, sizeof(cfg->pass), "");
    get_str(h, "tz", cfg->tz, sizeof(cfg->tz), CONFIG_CLOCK_TIMEZONE);
    get_str(h, "lat", cfg->lat, sizeof(cfg->lat), "");
    get_str(h, "lon", cfg->lon, sizeof(cfg->lon), "");
    get_str(h, "units", cfg->units, sizeof(cfg->units), "C");
    get_str(h, "name", cfg->name, sizeof(cfg->name), "");
    nvs_close(h);
}

esp_err_t settings_save(const clock_config_t *cfg)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    const char *keys[] = {"ssid", "pass", "tz", "lat", "lon", "units", "name"};
    const char *vals[] = {cfg->ssid, cfg->pass, cfg->tz, cfg->lat, cfg->lon, cfg->units, cfg->name};
    for (int i = 0; i < 7 && err == ESP_OK; i++) {
        err = nvs_set_str(h, keys[i], vals[i]);
    }
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

// --- Admin password: stored as a salted SHA-256, never in the clear

static void hash_password(const uint8_t salt[SALT_LEN], const char *pw, uint8_t out[HASH_LEN])
{
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    mbedtls_sha256_starts(&ctx, 0);
    mbedtls_sha256_update(&ctx, salt, SALT_LEN);
    mbedtls_sha256_update(&ctx, (const uint8_t *)pw, strlen(pw));
    mbedtls_sha256_finish(&ctx, out);
    mbedtls_sha256_free(&ctx);
}

bool settings_has_admin(void)
{
    nvs_handle_t h;
    size_t n = 0;
    bool has = false;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        has = nvs_get_blob(h, "admin_hash", NULL, &n) == ESP_OK && n == HASH_LEN;
        nvs_close(h);
    }
    return has;
}

bool settings_check_admin(const char *pw)
{
    uint8_t salt[SALT_LEN], want[HASH_LEN], got[HASH_LEN];
    size_t ns = sizeof(salt), nh = sizeof(want);
    nvs_handle_t h;
    if (!pw || nvs_open(NS, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    bool ok = nvs_get_blob(h, "admin_salt", salt, &ns) == ESP_OK && ns == SALT_LEN &&
              nvs_get_blob(h, "admin_hash", want, &nh) == ESP_OK && nh == HASH_LEN;
    nvs_close(h);
    if (!ok) {
        return false;
    }
    hash_password(salt, pw, got);
    uint8_t diff = 0;  // compare in constant time
    for (int i = 0; i < HASH_LEN; i++) {
        diff |= got[i] ^ want[i];
    }
    return diff == 0;
}

esp_err_t settings_set_admin(const char *pw)
{
    uint8_t salt[SALT_LEN], hash[HASH_LEN];
    esp_fill_random(salt, sizeof(salt));
    hash_password(salt, pw, hash);
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_blob(h, "admin_salt", salt, sizeof(salt));
    if (err == ESP_OK) {
        err = nvs_set_blob(h, "admin_hash", hash, sizeof(hash));
    }
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

void settings_clear_admin(void)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_erase_key(h, "admin_hash");
        nvs_erase_key(h, "admin_salt");
        nvs_commit(h);
        nvs_close(h);
    }
}

// --- Small values the UI changes

static int32_t get_i32(const char *key, int32_t fallback)
{
    nvs_handle_t h;
    int32_t v = fallback;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_i32(h, key, &v);
        nvs_close(h);
    }
    return v;
}

static void set_i32(const char *key, int32_t v)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_i32(h, key, v);
        nvs_commit(h);
        nvs_close(h);
    }
}

// --- Faces, kept by name ("analog"), so moving faces around in the code is harmless

static void get_str_key(const char *key, char *out, size_t len)
{
    nvs_handle_t h;
    out[0] = '\0';
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        get_str(h, key, out, len, "");
        nvs_close(h);
    }
}

static void set_str_key(const char *key, const char *v)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_str(h, key, v);
        nvs_commit(h);
        nvs_close(h);
    }
}

int settings_face_order(int *faces, int max)
{
    char list[FACE_LIST_LEN];
    get_str_key("faces", list, sizeof(list));
    int n = 0;
    for (char *save, *tok = strtok_r(list, ",", &save); tok && n < max; tok = strtok_r(NULL, ",", &save)) {
        int i = clock_ui_face_find(tok);
        if (i >= 0) {
            faces[n++] = i;
        }
    }
    return n;  // 0: nothing saved (or no face known any more), i.e. all faces
}

void settings_set_face_order(const int *faces, int n)
{
    char list[FACE_LIST_LEN] = "";
    for (int i = 0; i < n; i++) {
        if (i) {
            strlcat(list, ",", sizeof(list));
        }
        strlcat(list, clock_ui_face_name(faces[i]), sizeof(list));
    }
    set_str_key("faces", list);
}

int settings_get_start_face(void)
{
    char name[24];
    get_str_key("start_face", name, sizeof(name));
    return clock_ui_face_find(name);
}

void settings_set_start_face(int index)
{
    set_str_key("start_face", index >= 0 ? clock_ui_face_name(index) : "");
}

int settings_get_face(void)
{
    char name[24];
    get_str_key("face_name", name, sizeof(name));
    int i = clock_ui_face_find(name);
    return i >= 0 ? i : (int)get_i32("face", 0);  // 0.6.0 and older saved an index
}

void settings_set_face(int index)
{
    set_str_key("face_name", clock_ui_face_name(index));
}

int settings_get_radar_km(void) { return (int)get_i32("radar_km", CONFIG_CLOCK_RADAR_RANGE_KM); }
void settings_set_radar_km(int km) { set_i32("radar_km", km); }

void settings_get_update_branch(char *out, size_t len)
{
    char v[24];
    get_str_key("upd_branch", v, sizeof(v));
    strlcpy(out, v, len);
}
void settings_set_update_branch(const char *branch) { set_str_key("upd_branch", branch); }
bool settings_get_update_auto(void) { return get_i32("upd_auto", 1) != 0; }
void settings_set_update_auto(bool on) { set_i32("upd_auto", on ? 1 : 0); }

void settings_forget_wifi(void)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_erase_key(h, "ssid");
        nvs_erase_key(h, "pass");
        nvs_commit(h);
        nvs_close(h);
    }
}

void settings_factory_reset(void)
{
    // Everything, including the Wi-Fi driver's own copy of the last network.
    ESP_LOGW(TAG, "Factory reset");
    nvs_flash_deinit();
    nvs_flash_erase();
}
