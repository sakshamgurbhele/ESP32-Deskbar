#include "cast.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/ssl.h"
#include "mdns.h"
#include "net.h"
#include "sched.h"
#include "settings.h"
#include "text.h"

static const char *TAG = "cast";
#define NS "urn:x-cast:com.google.cast."
#define MAX_MSG (64 * 1024)

typedef struct { music_cmd_t c; float v; } cmd_t;
static QueueHandle_t s_cmds;
static model_t *P;  // only the music fields are used
static mbedtls_net_context s_net;
static mbedtls_ssl_context s_ssl;
static mbedtls_ssl_config s_conf;
static mbedtls_ctr_drbg_context s_rng;
static mbedtls_entropy_context s_ent;
static char s_ip[16], s_name[40], s_transport[64];
static int s_port, s_req, s_session, s_can;
static uint8_t *s_in, *s_out;
static int s_have;

static int64_t ms(void) { return esp_timer_get_time() / 1000; }
static const cJSON *obj(const cJSON *o, const char *k) { return o ? cJSON_GetObjectItemCaseSensitive(o, k) : NULL; }
static const char *str(const cJSON *o, const char *k) {
    const cJSON *v = obj(o, k);
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
}

// As much of a speaker's name as there's room for, without cutting a letter in half.
static void short_name(const char *from, char to[40]) {
    size_t n = strlen(from);
    if (n > 39) for (n = 39; n && (from[n] & 0xC0) == 0x80;) n--;
    memcpy(to, from, n), to[n] = 0;
}
static bool find(void) {
    mdns_result_t *res = NULL;
    if (mdns_query_ptr("_googlecast", "_tcp", 3000, 24, &res) != ESP_OK || !res) return false;
    bool found = false;
    for (int pass = 0; pass < 2 && !found; pass++)  // speakers first, then anything (TVs)
        for (mdns_result_t *r = res; r && !found; r = r->next) {
            const char *fn = "", *md = "";
            for (size_t i = 0; i < r->txt_count; i++) {
                if (!r->txt[i].key || !r->txt[i].value) continue;
                if (!strcmp(r->txt[i].key, "fn")) fn = r->txt[i].value;
                if (!strcmp(r->txt[i].key, "md")) md = r->txt[i].value;
            }
            bool speaker = strstr(md, "Home") || strstr(md, "Nest") || strstr(md, "Speaker") || strstr(md, "Audio");
            char its[40];
            short_name(fn, its);
            if (g_set.speaker[0] ? strcasecmp(its, g_set.speaker) != 0 : !pass && !speaker) continue;
            for (mdns_ip_addr_t *a = r->addr; a && !found; a = a->next)
                if (a->addr.type == ESP_IPADDR_TYPE_V4) {
                    snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&a->addr.u_addr.ip4));
                    s_port = r->port;
                    text_clean(fn, s_name, sizeof(s_name));
                    found = true;
                }
        }
    mdns_query_results_free(res);
    if (found) ESP_LOGI(TAG, "found a speaker");
    return found;
}

// -- messages: a length, then five protobuf fields --------------------------------------
static uint8_t *varint(uint8_t *p, unsigned v) {
    for (; v > 127; v >>= 7) *p++ = (uint8_t)(v | 128);
    *p++ = (uint8_t)v;
    return p;
}
static uint8_t *field(uint8_t *p, int id, const char *s) {
    size_t n = strlen(s);
    *p++ = (uint8_t)(id << 3 | 2);
    p = varint(p, n);
    memcpy(p, s, n);
    return p + n;
}
static bool send(const char *to, const char *ns, const char *json) {
    char full[64];
    snprintf(full, sizeof(full), NS "%s", ns);
    uint8_t *p = s_out + 4;
    *p++ = 1 << 3, *p++ = 0;
    p = field(p, 2, "sender-deskbar");
    p = field(p, 3, to);
    p = field(p, 4, full);
    *p++ = 5 << 3, *p++ = 0;
    p = field(p, 6, json);
    int n = p - s_out, body = n - 4, at = 0;
    s_out[0] = body >> 24, s_out[1] = body >> 16, s_out[2] = body >> 8, s_out[3] = body;
    while (at < n) {
        int r = mbedtls_ssl_write(&s_ssl, s_out + at, n - at);
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (r <= 0) return false;
        at += r;
    }
    return true;
}

static bool get_varint(const uint8_t **p, const uint8_t *end, uint32_t *v) {
    *v = 0;
    for (int s = 0; *p < end && s < 35; s += 7) {
        uint8_t b = *(*p)++;
        *v |= (uint32_t)(b & 127) << s;
        if (!(b & 128)) return true;
    }
    return false;
}

int cast_look(char name[][40], int max) {
    mdns_result_t *res = NULL;
    int n = 0;
    if (!net_online() || mdns_query_ptr("_googlecast", "_tcp", 3000, 24, &res) != ESP_OK) return 0;
    for (mdns_result_t *r = res; r && n < max; r = r->next)
        for (size_t i = 0; i < r->txt_count; i++)
            if (r->txt[i].key && r->txt[i].value && !strcmp(r->txt[i].key, "fn")) {
                bool twice = false;
                short_name(r->txt[i].value, name[n]);
                for (int k = 0; k < n; k++) twice |= !strcmp(name[k], name[n]);
                if (!twice) n++;
                break;
            }
    mdns_query_results_free(res);
    return n;
}
static volatile bool s_again;             // you picked another speaker
void cast_prefer(const char *name) {
    snprintf(g_set.speaker, sizeof(g_set.speaker), "%s", name);
    s_again = true;
}

static void nothing(void) {
    P->music_title[0] = P->music_artist[0] = P->music_app[0] = 0;
    strcpy(P->music_state, "IDLE");
    P->speaker_next = P->speaker_prev = P->speaker_seek = P->music_bt = false, P->music_dur = 0, s_session = 0, s_can = 0;
    P->music_art = 0;
}

static void on_receiver(const cJSON *st) {
    const cJSON *vol = obj(st, "volume"), *lv = obj(vol, "level"), *app = cJSON_GetArrayItem(obj(st, "applications"), 0);
    if (cJSON_IsNumber(lv)) P->music_vol = lv->valuedouble;
    if (cJSON_IsBool(obj(vol, "muted"))) P->music_muted = cJSON_IsTrue(obj(vol, "muted"));
    bool idle = !app || cJSON_IsTrue(obj(app, "isIdleScreen")) || !strcmp(str(app, "appId"), "E8C28D3C");
    const char *tr = idle ? "" : str(app, "transportId");
    if (idle) nothing();
    else text_clean(str(app, "displayName"), P->music_app, sizeof(P->music_app));
    if (!idle) P->music_bt = !strcmp(str(app, "appId"), "89EA58C1");
    if (!strcmp(tr, s_transport) || strlen(tr) >= sizeof(s_transport)) return;
    snprintf(s_transport, sizeof(s_transport), "%s", tr);
    s_session = 0;
    const cJSON *ns;
    cJSON_ArrayForEach(ns, obj(app, "namespaces")) if (!strcmp(str(ns, "name"), NS "media") && tr[0]) {
        char q[60];
        send(s_transport, "tp.connection", "{\"type\":\"CONNECT\",\"origin\":{}}");
        snprintf(q, sizeof(q), "{\"type\":\"GET_STATUS\",\"requestId\":%d}", ++s_req);
        send(s_transport, "media", q);
    }
}

// The cover's address, asking for a size near what's shown when the site offers it.
static void cover(const cJSON *images) {
    const cJSON *i, *best = NULL;
    int bw = 0;
    cJSON_ArrayForEach(i, images) {  // the smallest that's big enough, else the biggest
        const cJSON *v = obj(i, "width");
        int w = cJSON_IsNumber(v) ? v->valueint : 0;
        if (!str(i, "url")[0]) continue;
        if (!best || (bw < 280 ? w > bw : w >= 280 && w < bw)) best = i, bw = w;
    }
    const char *u = str(best, "url");
    char o[400], *p;
    if (!strncmp(u, "http://", 7) && (u[7] < '0' || u[7] > '9')) u += 7;
    else if (!strncmp(u, "https://", 8)) u += 8;
    else u = "";  // something on the home network, without encryption: do without
    if (strlen(u) > sizeof(o) - 40) u = "";
    snprintf(o, sizeof(o), "%s%s", u[0] ? "https://" : "", u);
    if ((p = strstr(o, "i.scdn.co/image/ab67616d0000b273"))) memcpy(p + 24, "00001e02", 8);  // Spotify: 300 instead of 640
    if ((p = strstr(o, ".googleusercontent.com/")) || (p = strstr(o, ".ggpht.com/"))) {      // YouTube Music
        char *e = strrchr(p, '=');
        strcpy(e && e > strrchr(p, '/') ? e : o + strlen(o), "=w300-h300-l90-rj");
    }
    if (strstr(o, "i.ytimg.com/") && (p = strstr(o, "/hqdefault"))) p[1] = 'm';  // the one without black bars
    P->music_art = sched_art(o);
}

static void on_media(const cJSON *st) {
    if (!cJSON_IsObject(st)) return;
    const cJSON *id = obj(st, "mediaSessionId"), *media = obj(st, "media"), *md = obj(media, "metadata"), *v;
    if (cJSON_IsNumber(id)) s_session = id->valueint;
    snprintf(P->music_state, sizeof(P->music_state), "%.11s", str(st, "playerState"));
    if (cJSON_IsNumber(v = obj(st, "supportedMediaCommands"))) s_can = v->valueint;
    P->speaker_next = s_can & (64 | 16), P->speaker_prev = s_can & (128 | 32), P->speaker_seek = s_can & 2;
    if (md) {  // progress-only updates leave it out
        text_clean(str(md, "title")[0] ? str(md, "title") : str(md, "songName"), P->music_title, sizeof(P->music_title));
        text_clean(str(md, "artist")[0] ? str(md, "artist") : str(md, "albumArtist")[0] ? str(md, "albumArtist") : str(md, "subtitle"), P->music_artist, sizeof(P->music_artist));
        cover(obj(md, "images"));
        P->music_dur = 0;
    }
    if (cJSON_IsNumber(v = obj(media, "duration"))) P->music_dur = v->valuedouble;
    if (cJSON_IsNumber(v = obj(st, "currentTime"))) P->music_pos = v->valuedouble, P->music_at = ms();
}

static bool message(const uint8_t *p, int n) {
    const uint8_t *end = p + n;
    char from[64] = "";
    char *json = NULL;
    while (p < end) {
        uint32_t key, v;
        if (!get_varint(&p, end, &key) || !get_varint(&p, end, &v)) break;
        if ((key & 7) == 0) continue;
        if ((key & 7) != 2 || v > (uint32_t)(end - p)) break;
        if (key >> 3 == 2) snprintf(from, sizeof(from), "%.*s", (int)v, (const char *)p);
        if (key >> 3 == 6 && !json && (json = heap_caps_malloc(v + 1, MALLOC_CAP_SPIRAM))) memcpy(json, p, v), json[v] = 0;
        p += v;
    }
    if (!json) return true;
    cJSON *j = cJSON_Parse(json);
    free(json);
    const char *t = str(j, "type");
    bool ok = true, news = true;
    if (!strcmp(t, "PING")) ok = send(from, "tp.heartbeat", "{\"type\":\"PONG\"}"), news = false;
    else if (!strcmp(t, "RECEIVER_STATUS")) on_receiver(obj(j, "status"));
    else if (!strcmp(t, "MEDIA_STATUS")) on_media(cJSON_GetArrayItem(obj(j, "status"), 0));
    else if (!strcmp(t, "CLOSE")) {
        news = false;
        if (!strcmp(from, "receiver-0")) ok = false;
        else if (!strcmp(from, s_transport)) s_transport[0] = 0;
    } else {
        news = false;
        if (!strncmp(t, "INVALID", 7) || !strcmp(t, "LOAD_FAILED")) ESP_LOGW(TAG, "the speaker refused that (%s)", t);
    }
    cJSON_Delete(j);
    if (news) app_music_state(P);
    return ok;
}

static bool pump(void) {  // read what's there and handle whole messages
    int r = mbedtls_ssl_read(&s_ssl, s_in + s_have, MAX_MSG - s_have);
    if (r == MBEDTLS_ERR_SSL_TIMEOUT || r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) return true;
    if (r <= 0) return false;
    s_have += r;
    while (s_have >= 4) {
        uint32_t n = (uint32_t)s_in[0] << 24 | s_in[1] << 16 | s_in[2] << 8 | s_in[3];
        if (n > MAX_MSG - 4) return false;
        if (s_have < (int)n + 4) break;
        if (!message(s_in + 4, n)) return false;
        s_have -= n + 4;
        memmove(s_in, s_in + 4 + n, s_have);
    }
    return true;
}

static bool command(music_cmd_t c, float v) {
    char q[140];
    if (c == M_VOLUME || c == M_MUTE) {
        if (c == M_MUTE || P->music_muted) {  // touching the volume also turns the sound back on
            P->music_muted = !P->music_muted;
            snprintf(q, sizeof(q), "{\"type\":\"SET_VOLUME\",\"requestId\":%d,\"volume\":{\"muted\":%s}}", ++s_req, P->music_muted ? "true" : "false");
            if (!send("receiver-0", "receiver", q)) return false;
        }
        if (c == M_VOLUME) {
            P->music_vol = v < 0 ? 0 : v > 1 ? 1 : v;
            snprintf(q, sizeof(q), "{\"type\":\"SET_VOLUME\",\"requestId\":%d,\"volume\":{\"level\":%.2f}}", ++s_req, P->music_vol);
            if (!send("receiver-0", "receiver", q)) return false;
        }
        app_music_state(P);
        return true;
    }
    if (!s_transport[0] || !s_session) return true;
    if (c == M_TOGGLE) {
        bool stop = !strcmp(P->music_state, "PLAYING") || !strcmp(P->music_state, "BUFFERING");
        snprintf(q, sizeof(q), "{\"type\":\"%s\",\"requestId\":%d,\"mediaSessionId\":%d}", stop ? "PAUSE" : "PLAY", ++s_req, s_session);
        if (P->music_at && stop) P->music_pos += (ms() - P->music_at) / 1000.0f;
        P->music_at = ms();
        strcpy(P->music_state, stop ? "PAUSED" : "PLAYING");  // shown at once; the speaker's answer has the last word
        app_music_state(P);
    } else if (c == M_SEEK) {
        snprintf(q, sizeof(q), "{\"type\":\"SEEK\",\"requestId\":%d,\"mediaSessionId\":%d,\"currentTime\":%.1f}", ++s_req, s_session, v < 0 ? 0 : v);
        P->music_pos = v < 0 ? 0 : v, P->music_at = ms();
        app_music_state(P);
    } else snprintf(q, sizeof(q), "{\"type\":\"QUEUE_UPDATE\",\"requestId\":%d,\"mediaSessionId\":%d,\"jump\":%d}", ++s_req, s_session, c == M_NEXT ? 1 : -1);
    return send(s_transport, "media", q);
}

static void session(void) {
    char port[8];
    snprintf(port, sizeof(port), "%d", s_port);
    mbedtls_net_init(&s_net);
    mbedtls_ssl_init(&s_ssl);
    if (mbedtls_net_connect(&s_net, s_ip, port, MBEDTLS_NET_PROTO_TCP) || mbedtls_ssl_setup(&s_ssl, &s_conf)) goto out;
    mbedtls_ssl_set_bio(&s_ssl, &s_net, mbedtls_net_send, NULL, mbedtls_net_recv_timeout);
    for (int r, tries = 0; (r = mbedtls_ssl_handshake(&s_ssl));)
        if ((r != MBEDTLS_ERR_SSL_WANT_READ && r != MBEDTLS_ERR_SSL_WANT_WRITE && r != MBEDTLS_ERR_SSL_TIMEOUT) || ++tries > 70) goto out;
    s_have = 0, s_transport[0] = 0;
    nothing();
    snprintf(P->music_where, sizeof(P->music_where), "%.27s", s_name);
    char q[60];
    snprintf(q, sizeof(q), "{\"type\":\"GET_STATUS\",\"requestId\":%d}", ++s_req);
    if (!send("receiver-0", "tp.connection", "{\"type\":\"CONNECT\",\"origin\":{}}") || !send("receiver-0", "receiver", q)) goto out;
    P->speaker = true;
    ESP_LOGI(TAG, "connected to the speaker");
    xQueueReset(s_cmds);
    for (int64_t ping = ms(); net_online() && !s_again;) {
        if (!pump()) break;
        cmd_t c, next;
        bool ok = true;
        while (ok && xQueueReceive(s_cmds, &c, 0) == pdTRUE) {
            while (c.c == M_VOLUME && xQueuePeek(s_cmds, &next, 0) == pdTRUE && next.c == M_VOLUME) xQueueReceive(s_cmds, &c, 0);  // only the last one counts
            ok = command(c.c, c.v);
        }
        if (ok && ms() - ping > 5000) ping = ms(), ok = send("receiver-0", "tp.heartbeat", "{\"type\":\"PING\"}");
        if (!ok) break;
    }
    ESP_LOGI(TAG, "speaker connection closed");
out:
    mbedtls_ssl_free(&s_ssl);
    mbedtls_net_free(&s_net);
    P->speaker = false;
    nothing();
    app_music_state(P);
}

static void task(void *arg) {
    for (int fails = 0;;) {
        if (!net_online()) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        if (s_again) s_again = false, s_ip[0] = 0;
        if (s_ip[0] || find()) {
            int64_t t = ms();
            session();
            if (ms() - t > 30000) fails = 0;
            else if (++fails >= 3) s_ip[0] = 0, fails = 0;  // it may have a new address: look again
        }
        for (int i = s_ip[0] ? 3 : 30; i > 0 && !s_again; i--) vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

void cast_do(music_cmd_t c, float v) {
    cmd_t m = {c, v};
    if (s_cmds) xQueueSend(s_cmds, &m, 0);
}

void cast_start(void) {
    P = heap_caps_calloc(1, sizeof(*P), MALLOC_CAP_SPIRAM);
    s_in = heap_caps_malloc(MAX_MSG, MALLOC_CAP_SPIRAM), s_out = heap_caps_malloc(2048, MALLOC_CAP_SPIRAM);
    s_cmds = xQueueCreate(8, sizeof(cmd_t));
    mbedtls_ctr_drbg_init(&s_rng);
    mbedtls_entropy_init(&s_ent);
    mbedtls_ssl_config_init(&s_conf);
    if (!P || !s_in || !s_out || mbedtls_ctr_drbg_seed(&s_rng, mbedtls_entropy_func, &s_ent, NULL, 0) ||
        mbedtls_ssl_config_defaults(&s_conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT)) return;
    // Cast speakers use a certificate they made themselves, so there's nothing to check
    // it against: every Cast app works this way. Only this local connection skips it.
    mbedtls_ssl_conf_authmode(&s_conf, MBEDTLS_SSL_VERIFY_NONE);
    mbedtls_ssl_conf_rng(&s_conf, mbedtls_ctr_drbg_random, &s_rng);
    mbedtls_ssl_conf_read_timeout(&s_conf, 70);
    nothing();
    xTaskCreatePinnedToCore(task, "cast", 9 * 1024, NULL, 3, NULL, 0);
}
