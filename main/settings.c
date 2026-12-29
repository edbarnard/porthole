// Porthole's own settings, kept with the library's in NVS namespace "clock" (hab_settings):
// radar location, units, faces, radar range. Wi-Fi, name, time zone and the admin password
// are the library's (hab_settings.h).
#include "app.h"
#include "clock_ui.h"
#include "hab_settings.h"

#include <string.h>

void settings_load(clock_config_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    hab_settings_get_str("lat", cfg->lat, sizeof(cfg->lat), "");
    hab_settings_get_str("lon", cfg->lon, sizeof(cfg->lon), "");
    hab_settings_get_str("units", cfg->units, sizeof(cfg->units), "C");
}

esp_err_t settings_save(const clock_config_t *cfg)
{
    const char *keys[] = {"lat", "lon", "units"};
    const char *vals[] = {cfg->lat, cfg->lon, cfg->units};
    return hab_settings_set_strs(keys, vals, 3);
}

// --- Faces, kept by name ("analog"), so moving faces around in the code is harmless

static void get_str_key(const char *key, char *out, size_t len)
{
    hab_settings_get_str(key, out, len, "");
}

static void set_str_key(const char *key, const char *v)
{
    hab_settings_set_str(key, v);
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
    return i >= 0 ? i : (int)hab_settings_get_i32("face", 0);  // 0.6.0 and older saved an index
}

void settings_set_face(int index)
{
    set_str_key("face_name", clock_ui_face_name(index));
}

int settings_get_radar_km(void) { return (int)hab_settings_get_i32("radar_km", CONFIG_CLOCK_RADAR_RANGE_KM); }
void settings_set_radar_km(int km) { hab_settings_set_i32("radar_km", km); }
