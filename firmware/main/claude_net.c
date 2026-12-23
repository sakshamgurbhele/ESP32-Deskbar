#include "claude_net.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include "claude.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "net.h"
#include "sched.h"
#include "settings.h"

#define PORT 8788
static const char *TAG = "claude";
static volatile int s_heard;

static void task(void *arg) {
    uint8_t buf[CLAUDE_MAX + 1], key[CLAUDE_KEY], ack[8];
    int sock = -1;
    for (;;) {
        if (!net_online() || !g_set.claude[0]) {  // nothing to listen for
            if (sock >= 0) close(sock), sock = -1;
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        if (sock < 0) {
            struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(PORT), .sin_addr.s_addr = htonl(INADDR_ANY)};
            struct timeval tv = {.tv_sec = 2};
            sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (sock < 0 || bind(sock, (struct sockaddr *)&a, sizeof(a)) < 0) {
                ESP_LOGW(TAG, "can't listen");
                if (sock >= 0) close(sock), sock = -1;
                vTaskDelay(pdMS_TO_TICKS(10000));
                continue;
            }
            setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        }
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        int n = recvfrom(sock, buf, sizeof(buf), 0, (struct sockaddr *)&from, &fl);
        claude_msg_t m;
        int64_t now = time(NULL);
        if (n <= 0 || !claude_hex(g_set.claude, key) || !claude_open(key, buf, n, &m, ack)) continue;
        if (now > 1700000000 && (m.t / 1000 < now - 300 || m.t / 1000 > now + 300)) continue;  // an old message played back
        sendto(sock, ack, sizeof(ack), 0, (struct sockaddr *)&from, fl);
        s_heard++;
        if (m.kind != '?') app_claude(&m);
    }
}

bool claude_net_key(const char *hex) {
    uint8_t key[CLAUDE_KEY];
    if (hex[0] && !claude_hex(hex, key)) return false;
    snprintf(g_set.claude, sizeof(g_set.claude), "%s", hex);
    return settings_save();
}
int claude_net_heard(void) { return s_heard; }
void claude_net_start(void) { xTaskCreatePinnedToCore(task, "claude", 4096, NULL, 3, NULL, 0); }
