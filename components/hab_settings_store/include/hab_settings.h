// Habitaculum: saved settings in NVS, in one namespace the app chooses.
//
// Library components keep their values under these keys, which apps must not use for
// anything else: "ssid", "pass", "name", "tz", "admin_salt", "admin_hash", "upd_branch",
// "upd_auto". Apps store their own values with the get/set helpers.
//
// NVS survives firmware updates; hab_settings_factory_reset() or `idf.py erase-flash` clears it.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HAB_SSID_LEN 33  // 32 characters + NUL
#define HAB_PASS_LEN 65
#define HAB_NAME_LEN 33
#define HAB_TZ_LEN 64

// Initialises NVS (erasing it if its layout changed) and selects the namespace. Call first.
void hab_settings_init(const char *nvs_namespace);

// --- Generic values
void hab_settings_get_str(const char *key, char *out, size_t len, const char *fallback);
esp_err_t hab_settings_set_str(const char *key, const char *value);
int32_t hab_settings_get_i32(const char *key, int32_t fallback);
esp_err_t hab_settings_set_i32(const char *key, int32_t value);
// Several strings in one commit.
esp_err_t hab_settings_set_strs(const char *const *keys, const char *const *values, int n);

// --- Wi-Fi network
void hab_settings_get_wifi(char ssid[HAB_SSID_LEN], char pass[HAB_PASS_LEN]);
esp_err_t hab_settings_set_wifi(const char *ssid, const char *pass);
void hab_settings_forget_wifi(void);  // the next start opens setup

// --- Name on the network (<name>.local). "" = the default name (see hab_wifi_name_for()).
void hab_settings_get_name(char out[HAB_NAME_LEN]);

// --- Time zone, a POSIX TZ string. Default: CONFIG_HAB_DEFAULT_TIMEZONE.
void hab_settings_get_tz(char out[HAB_TZ_LEN]);

// --- Admin password, stored as a salted SHA-256, never in the clear
bool hab_settings_has_admin(void);
bool hab_settings_check_admin(const char *password);
esp_err_t hab_settings_set_admin(const char *password);
void hab_settings_clear_admin(void);

// Erases all of NVS, the Wi-Fi driver's own storage included. Restart afterwards.
void hab_settings_factory_reset(void);

#ifdef __cplusplus
}
#endif
