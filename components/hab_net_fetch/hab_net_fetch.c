// Habitaculum: HTTPS GET into a heap buffer. See hab_net_fetch.h.
#include "hab_net_fetch.h"

#include <stdlib.h>
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"

#define MAX_BODY (512 * 1024)

// Bodies (and what apps parse from them) can be a few hundred KB: PSRAM when there is some.
static void *body_malloc(size_t n)
{
#if CONFIG_SPIRAM
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    return p ? p : malloc(n);
#else
    return malloc(n);
#endif
}

static void *body_realloc(void *p, size_t n)
{
#if CONFIG_SPIRAM
    if (esp_ptr_external_ram(p)) {
        return heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM);
    }
#endif
    return realloc(p, n);
}

int hab_http_get(const char *url, const char *user_agent, char **out)
{
    *out = NULL;
    esp_http_client_config_t cfg = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 8000,
        .user_agent = user_agent,
        .buffer_size = 4096,
        .buffer_size_tx = 2048,  // GitHub's download redirects go to very long URLs
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) {
        return -1;
    }
    int status = -1;
    for (int hop = 0; hop < 5; hop++) {
        if (esp_http_client_open(c, 0) != ESP_OK) {
            status = -1;
            break;
        }
        esp_http_client_fetch_headers(c);
        status = esp_http_client_get_status_code(c);
        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            // Follow it (as esp_https_ota does): drop this body, then open the new URL.
            esp_http_client_flush_response(c, NULL);
            if (esp_http_client_set_redirection(c) != ESP_OK) {
                break;
            }
            continue;
        }
        size_t cap = 64 * 1024, len = 0;
        char *buf = body_malloc(cap);
        while (buf) {
            if (len + 4096 + 1 > cap) {
                if (cap >= MAX_BODY) {
                    break;  // more than we'd ever draw; parse what we have (it will fail cleanly)
                }
                char *bigger = body_realloc(buf, cap * 2);
                if (!bigger) {
                    break;
                }
                buf = bigger;
                cap *= 2;
            }
            int r = esp_http_client_read(c, buf + len, 4096);
            if (r <= 0) {
                break;
            }
            len += (size_t)r;
        }
        if (buf) {
            buf[len] = '\0';
            *out = buf;
        }
        break;
    }
    esp_http_client_cleanup(c);
    return status;
}
