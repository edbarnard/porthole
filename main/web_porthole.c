// Porthole's parts of the settings page (hab_web_settings shows the rest):
//   - a Faces block: which faces to show, their order, the start face and the solar dial
//     center (POST /faces, applied at once)
//   - a Location section in the main form: latitude, longitude and temperature units
#include "app.h"
#include "clock_ui.h"
#include "hab_web.h"

#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "hab_board_display.h"

static const char *TAG = "web";

#define put hab_web_put
#define putf hab_web_putf
#define put_esc hab_web_put_esc

// --- Faces

static void faces_block(httpd_req_t *req)
{
    int order[16];
    int n = settings_face_order(order, 16);
    int count = clock_ui_face_count();
    if (n == 0) {  // nothing saved: all faces, built-in order
        for (n = 0; n < count && n < 16; n++) {
            order[n] = n;
        }
    }
    put(req, "<form method=\"post\" action=\"/faces\"><fieldset><legend>Faces</legend>"
             "<p class=\"note\">Swiping goes through the ticked faces in this order.</p><div>");
    // The shown faces in their order, then the hidden ones.
    for (int k = 0; k < count; k++) {
        bool shown = k < n;
        int i = k;
        if (shown) {
            i = order[k];
        } else {
            // the (k - n)th face that isn't in the order
            int skip = k - n;
            for (i = 0; i < count; i++) {
                bool in = false;
                for (int j = 0; j < n; j++) {
                    in |= order[j] == i;
                }
                if (!in && skip-- == 0) {
                    break;
                }
            }
        }
        putf(req, "<div class=\"face\"><label><input type=\"checkbox\" name=\"f\" value=\"%s\"%s>",
             clock_ui_face_name(i), shown ? " checked" : "");
        put_esc(req, clock_ui_face_title(i));
        put(req, "</label><button type=\"button\" onclick=\"mv(this,-1)\" aria-label=\"Move up\">&uarr;</button>"
                 "<button type=\"button\" onclick=\"mv(this,1)\" aria-label=\"Move down\">&darr;</button></div>");
    }
    int start = settings_get_start_face();
    putf(req, "</div><label>After a restart, show</label><select name=\"start\">"
              "<option value=\"\"%s>The face that was showing</option>", start < 0 ? " selected" : "");
    for (int i = 0; i < count; i++) {
        putf(req, "<option value=\"%s\"%s>", clock_ui_face_name(i), i == start ? " selected" : "");
        put_esc(req, clock_ui_face_title(i));
        put(req, "</option>");
    }
    int center = settings_get_solar_center();
    putf(req, "</select><label>Solar dial center</label><select name=\"solar\">"
              "<option value=\"hands\"%s>Hands</option>"
              "<option value=\"24\"%s>Digital, 24-hour</option>"
              "<option value=\"12\"%s>Digital, 12-hour</option>",
         center == CLOCK_UI_SOLAR_HANDS ? " selected" : "",
         center == CLOCK_UI_SOLAR_DIGITAL_24 ? " selected" : "",
         center == CLOCK_UI_SOLAR_DIGITAL_12 ? " selected" : "");
    put(req, "</select><button>Save faces</button></fieldset></form>"
             "<script>function mv(b,d){var r=b.parentNode,p=r.parentNode,"
             "o=d<0?r.previousElementSibling:r.nextElementSibling;"
             "if(o)p.insertBefore(d<0?r:o,d<0?o:r)}</script>");
}

// Every value of key `f`, in the order the form sent them (the order on the page).
static int form_faces(const char *body, int *faces, int max)
{
    int n = 0;
    for (const char *p = body; p && *p && n < max;) {
        const char *end = strchr(p, '&');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (len > 2 && len < 40 && p[0] == 'f' && p[1] == '=') {
            char raw[40], name[40];
            memcpy(raw, p + 2, len - 2);
            raw[len - 2] = '\0';
            hab_web_url_decode(raw, name, sizeof(name));
            int i = clock_ui_face_find(name);
            if (i >= 0) {
                faces[n++] = i;
            }
        }
        p = end ? end + 1 : NULL;
    }
    return n;
}

static esp_err_t faces_post(httpd_req_t *req)
{
    if (!hab_web_authorized(req)) {
        return ESP_OK;
    }
    char *body = hab_web_read_body(req);
    if (!body) {
        return ESP_FAIL;
    }
    int order[16];
    int n = form_faces(body, order, 16);
    char start[24];
    hab_web_form_get(body, "start", start, sizeof(start));
    char solar[12];
    hab_web_form_get(body, "solar", solar, sizeof(solar));
    clock_ui_solar_center_t center = !strcmp(solar, "24")   ? CLOCK_UI_SOLAR_DIGITAL_24
                                     : !strcmp(solar, "12") ? CLOCK_UI_SOLAR_DIGITAL_12
                                                            : CLOCK_UI_SOLAR_HANDS;
    free(body);
    if (n == 0) {
        hab_web_settings_page(req, "Tick at least one face.", false);
        return ESP_OK;
    }
    // All faces in the built-in order is saved as "all", so faces added later show up too.
    bool builtin = n == clock_ui_face_count();
    for (int i = 0; builtin && i < n; i++) {
        builtin = order[i] == i;
    }
    settings_set_face_order(order, builtin ? 0 : n);
    settings_set_start_face(clock_ui_face_find(start));
    settings_set_solar_center(center);
    hab_board_display_lock(0);
    clock_ui_set_order(order, n);
    clock_ui_set_solar_dial_center(center);
    hab_board_display_unlock();
    ESP_LOGI(TAG, "Faces saved (%d shown)", n);
    hab_web_redirect(req, "/?saved=faces");
    return ESP_OK;
}

// --- Location and units (in the main form)

static void location_from(const char *posted, clock_config_t *c)
{
    settings_load(c);
    if (posted) {
        hab_web_form_get(posted, "lat", c->lat, sizeof(c->lat));
        hab_web_form_get(posted, "lon", c->lon, sizeof(c->lon));
        char units[4];
        hab_web_form_get(posted, "units", units, sizeof(units));
        if (units[0] == 'C' || units[0] == 'F') {
            c->units[0] = units[0];
            c->units[1] = '\0';
        }
    }
}

static void location_render(httpd_req_t *req, const char *posted)
{
    clock_config_t c;
    location_from(posted, &c);
    put(req, "<fieldset><legend>Location</legend><label>Latitude</label>"
             "<input name=\"lat\" inputmode=\"decimal\" maxlength=\"15\" value=\"");
    put_esc(req, c.lat);
    put(req, "\"><label>Longitude (east is positive)</label><input name=\"lon\" inputmode=\"decimal\" maxlength=\"15\" "
             "value=\"");
    put_esc(req, c.lon);
    put(req, "\"><p class=\"note\">Decimal degrees, e.g. 51.4775 and -0.4614. For the flight radar (sent to "
             "adsb.fi), the weather (sent to Open-Meteo) and the Moon face. Leave both empty to turn the radar "
             "and weather off.</p>");
    bool f = c.units[0] == 'F';
    putf(req, "<label>Temperatures in</label><select name=\"units\">"
              "<option value=\"C\"%s>Celsius</option><option value=\"F\"%s>Fahrenheit</option></select>"
              "</fieldset>",
         f ? "" : " selected", f ? " selected" : "");
}

static bool parse_coord(const char *s, double limit)
{
    char *end;
    double v = strtod(s, &end);
    while (*end == ' ') {
        end++;
    }
    return end != s && *end == '\0' && v >= -limit && v <= limit;
}

static const char *location_validate(const char *posted)
{
    clock_config_t c;
    location_from(posted, &c);
    if ((c.lat[0] || c.lon[0]) && !(parse_coord(c.lat, 90) && parse_coord(c.lon, 180))) {
        return "Enter both latitude (-90 to 90) and longitude (-180 to 180) as decimal degrees, or leave both empty.";
    }
    return NULL;
}

static void location_save(const char *posted)
{
    clock_config_t c;
    location_from(posted, &c);
    settings_save(&c);
}

static const hab_web_section_t s_location = {
    .render = location_render,
    .validate = location_validate,
    .save = location_save,
};

void web_porthole_start(void)
{
    hab_web_add_block(faces_block);
    hab_web_add_section(&s_location);
    static const httpd_uri_t faces = {.uri = "/faces", .method = HTTP_POST, .handler = faces_post};
    ESP_ERROR_CHECK(hab_web_register(&faces));
}
