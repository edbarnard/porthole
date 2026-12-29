// Habitaculum: saved settings in NVS. See hab_settings.h.
#include "hab_settings.h"

#include <string.h>
#include "esp_log.h"
#include "esp_random.h"
#include "mbedtls/sha256.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "hab_settings";

#define SALT_LEN 16
#define HASH_LEN 32

static char s_ns[16] = "hab";

void hab_settings_init(const char *nvs_namespace)
{
    if (nvs_namespace && nvs_namespace[0]) {
        strlcpy(s_ns, nvs_namespace, sizeof(s_ns));
    }
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS layout changed; erasing");
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

// --- Generic values

void hab_settings_get_str(const char *key, char *out, size_t len, const char *fallback)
{
    nvs_handle_t h;
    size_t n = len;
    if (nvs_open(s_ns, NVS_READONLY, &h) != ESP_OK) {
        strlcpy(out, fallback, len);
        return;
    }
    if (nvs_get_str(h, key, out, &n) != ESP_OK) {
        strlcpy(out, fallback, len);
    }
    nvs_close(h);
}

esp_err_t hab_settings_set_strs(const char *const *keys, const char *const *values, int n)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(s_ns, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    for (int i = 0; i < n && err == ESP_OK; i++) {
        err = nvs_set_str(h, keys[i], values[i]);
    }
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

esp_err_t hab_settings_set_str(const char *key, const char *value)
{
    return hab_settings_set_strs(&key, &value, 1);
}

int32_t hab_settings_get_i32(const char *key, int32_t fallback)
{
    nvs_handle_t h;
    int32_t v = fallback;
    if (nvs_open(s_ns, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_i32(h, key, &v) != ESP_OK) {
            v = fallback;
        }
        nvs_close(h);
    }
    return v;
}

esp_err_t hab_settings_set_i32(const char *key, int32_t value)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(s_ns, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_i32(h, key, value);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

static void erase_keys(const char *const *keys, int n)
{
    nvs_handle_t h;
    if (nvs_open(s_ns, NVS_READWRITE, &h) == ESP_OK) {
        for (int i = 0; i < n; i++) {
            nvs_erase_key(h, keys[i]);
        }
        nvs_commit(h);
        nvs_close(h);
    }
}

// --- Wi-Fi, name, time zone

void hab_settings_get_wifi(char ssid[HAB_SSID_LEN], char pass[HAB_PASS_LEN])
{
    hab_settings_get_str("ssid", ssid, HAB_SSID_LEN, "");
    hab_settings_get_str("pass", pass, HAB_PASS_LEN, "");
}

esp_err_t hab_settings_set_wifi(const char *ssid, const char *pass)
{
    const char *keys[] = {"ssid", "pass"};
    const char *vals[] = {ssid, pass};
    return hab_settings_set_strs(keys, vals, 2);
}

void hab_settings_forget_wifi(void)
{
    static const char *const keys[] = {"ssid", "pass"};
    erase_keys(keys, 2);
}

void hab_settings_get_name(char out[HAB_NAME_LEN])
{
    hab_settings_get_str("name", out, HAB_NAME_LEN, "");
}

void hab_settings_get_tz(char out[HAB_TZ_LEN])
{
    hab_settings_get_str("tz", out, HAB_TZ_LEN, CONFIG_HAB_DEFAULT_TIMEZONE);
}

// --- Admin password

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

bool hab_settings_has_admin(void)
{
    nvs_handle_t h;
    size_t n = 0;
    bool has = false;
    if (nvs_open(s_ns, NVS_READONLY, &h) == ESP_OK) {
        has = nvs_get_blob(h, "admin_hash", NULL, &n) == ESP_OK && n == HASH_LEN;
        nvs_close(h);
    }
    return has;
}

bool hab_settings_check_admin(const char *pw)
{
    uint8_t salt[SALT_LEN], want[HASH_LEN], got[HASH_LEN];
    size_t ns = sizeof(salt), nh = sizeof(want);
    nvs_handle_t h;
    if (!pw || nvs_open(s_ns, NVS_READONLY, &h) != ESP_OK) {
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

esp_err_t hab_settings_set_admin(const char *pw)
{
    uint8_t salt[SALT_LEN], hash[HASH_LEN];
    esp_fill_random(salt, sizeof(salt));
    hash_password(salt, pw, hash);
    nvs_handle_t h;
    esp_err_t err = nvs_open(s_ns, NVS_READWRITE, &h);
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

void hab_settings_clear_admin(void)
{
    static const char *const keys[] = {"admin_hash", "admin_salt"};
    erase_keys(keys, 2);
}

void hab_settings_factory_reset(void)
{
    ESP_LOGW(TAG, "Factory reset");
    nvs_flash_deinit();
    nvs_flash_erase();
}
