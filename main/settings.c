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
// Saved: "faces", the shown faces in swipe order ("" for all, built-in order), and
// "faces_off", the faces turned off. A face in neither list was added by an update since
// the last save, and goes on the end of the order so it shows up without a visit to the
// settings page. Firmware before "faces_off" saved only the order; the faces it knew are
// these, so a face missing from such an order was turned off on purpose.
#define FACES_OFF_UNSET "?"
static const char LEGACY_FACES[] =
    "analog,segments,dni-earth,dni-time,dni-seconds,radar,mac,xmas,moon,console,weather";

static bool name_in_list(const char *list, const char *name)
{
    size_t len = strlen(name);
    for (const char *p = list; (p = strstr(p, name)) != NULL; p += len) {
        bool starts = p == list || p[-1] == ',';
        bool ends = p[len] == '\0' || p[len] == ',';
        if (starts && ends) {
            return true;
        }
    }
    return false;
}

int settings_face_order(int *faces, int max)
{
    char list[FACE_LIST_LEN];
    get_str_key("faces", list, sizeof(list));
    char off[FACE_LIST_LEN];
    hab_settings_get_str("faces_off", off, sizeof(off), FACES_OFF_UNSET);
    if (strcmp(off, FACES_OFF_UNSET) == 0) {
        strlcpy(off, LEGACY_FACES, sizeof(off));  // saved by older firmware, or never saved
    }
    bool saved = list[0] != '\0';
    char known[FACE_LIST_LEN];  // the shown faces, for spotting new ones below
    strlcpy(known, list, sizeof(known));
    int n = 0;
    for (char *save, *tok = strtok_r(list, ",", &save); tok && n < max; tok = strtok_r(NULL, ",", &save)) {
        int i = clock_ui_face_find(tok);
        if (i >= 0) {
            faces[n++] = i;
        }
    }
    if (!saved) {
        return 0;  // nothing saved: all faces
    }
    int count = clock_ui_face_count();
    for (int i = 0; i < count && n < max; i++) {
        const char *name = clock_ui_face_name(i);
        if (!name_in_list(known, name) && !name_in_list(off, name)) {
            faces[n++] = i;  // new since the order was saved
        }
    }
    return n;  // 0: no face known any more, i.e. all faces
}

void settings_set_face_order(const int *faces, int n)
{
    char list[FACE_LIST_LEN] = "";
    char off[FACE_LIST_LEN] = "";
    for (int i = 0; i < n; i++) {
        if (i) {
            strlcat(list, ",", sizeof(list));
        }
        strlcat(list, clock_ui_face_name(faces[i]), sizeof(list));
    }
    int count = clock_ui_face_count();
    for (int i = 0; n > 0 && i < count; i++) {
        bool shown = false;
        for (int j = 0; j < n; j++) {
            shown |= faces[j] == i;
        }
        if (!shown) {
            if (off[0]) {
                strlcat(off, ",", sizeof(off));
            }
            strlcat(off, clock_ui_face_name(i), sizeof(off));
        }
    }
    const char *keys[] = {"faces", "faces_off"};
    const char *values[] = {list, off};
    hab_settings_set_strs(keys, values, 2);
}

int settings_get_solar_center(void)
{
    return hab_settings_get_i32("solar_center", CLOCK_UI_SOLAR_HANDS);
}

void settings_set_solar_center(int center)
{
    hab_settings_set_i32("solar_center", center);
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
