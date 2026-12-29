// Tiny DNS server for setup mode: answers every A query with the device's own address.
// Phones check for internet access by fetching a known URL; landing on the device's web
// server instead makes them pop up the setup page (a captive portal).
#include "dns_server.h"

#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"

static const char *TAG = "hab_dns";

#define DNS_PORT 53
#define MAX_PACKET 512

static uint32_t s_addr;  // network byte order

// Length of the encoded name starting at p (labels ending in a zero byte), or -1.
static int name_len(const uint8_t *p, const uint8_t *end)
{
    const uint8_t *s = p;
    while (p < end && *p) {
        if (*p & 0xC0) {
            return -1;  // compression pointers don't appear in questions
        }
        p += *p + 1;
    }
    return p < end ? (int)(p - s) + 1 : -1;
}

static void dns_task(void *arg)
{
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(DNS_PORT), .sin_addr.s_addr = INADDR_ANY};
    if (sock < 0 || bind(sock, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        ESP_LOGE(TAG, "Can't listen on port %d", DNS_PORT);
        if (sock >= 0) {
            close(sock);
        }
        vTaskDelete(NULL);
        return;
    }
    static uint8_t buf[MAX_PACKET];
    for (;;) {
        struct sockaddr_in from;
        socklen_t from_len = sizeof(from);
        int n = recvfrom(sock, buf, sizeof(buf) - 16, 0, (struct sockaddr *)&from, &from_len);
        if (n < 12) {
            continue;
        }
        uint16_t qdcount = (uint16_t)(buf[4] << 8 | buf[5]);
        if ((buf[2] & 0x80) || qdcount != 1) {
            continue;  // not a query, or not one we understand
        }
        int nl = name_len(buf + 12, buf + n);
        if (nl < 0 || 12 + nl + 4 > n) {
            continue;
        }
        const uint8_t *q = buf + 12 + nl;
        uint16_t qtype = (uint16_t)(q[0] << 8 | q[1]);
        int len = 12 + nl + 4;  // header + the question, echoed back

        buf[2] = 0x81;  // response, recursion desired
        buf[3] = 0x80;  // recursion available, no error
        buf[6] = buf[7] = 0;                    // answers (set below)
        buf[8] = buf[9] = buf[10] = buf[11] = 0;  // no authority or additional records
        if (qtype == 1) {  // A: point it at us. Anything else gets an empty answer.
            buf[7] = 1;
            uint8_t *a = buf + len;
            const uint8_t answer[] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4};  // name ptr, A, IN, TTL 60, 4 bytes
            memcpy(a, answer, sizeof(answer));
            memcpy(a + sizeof(answer), &s_addr, 4);
            len += (int)sizeof(answer) + 4;
        }
        sendto(sock, buf, len, 0, (struct sockaddr *)&from, from_len);
    }
}

void hab_dns_server_start(const char *ip)
{
    static bool started;
    if (started) {
        return;
    }
    started = true;
    s_addr = inet_addr(ip);
    xTaskCreate(dns_task, "dns", 3072, NULL, 4, NULL);
}
