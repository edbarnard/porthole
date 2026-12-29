// Habitaculum: HTTPS GET into a heap buffer (PSRAM when the chip has it), following up to
// five redirects (GitHub release downloads redirect to very long URLs). TLS uses the
// ESP-IDF certificate bundle.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// GET `url` into a malloc'd, NUL-terminated buffer in *out (free() it; NULL if nothing was
// read). Bodies are cut at 512 KB. Returns the HTTP status, or -1 if there was no connection.
int hab_http_get(const char *url, const char *user_agent, char **out);

#ifdef __cplusplus
}
#endif
