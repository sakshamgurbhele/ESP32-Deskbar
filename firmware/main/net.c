// Wi-Fi and the setup page. No server and no pairing: once the bar is on your
// Wi-Fi it looks after itself (sched.c fetches everything, cast.c talks to the
// Google Home).
//
// First start, or chosen from the menu (hold the screen), or BOOT held 3 s: the bar opens a WPA2 hotspot "Deskbar-setup" with
// a fresh password shown on its screen. Its page sets the Wi-Fi, your town, team,
// calendar and speaker. All of it is kept on the bar.

#include "net.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mdns.h"
#include "sched.h"
#include "settings.h"
#include "webform.h"

static const char *TAG = "net";

#define SETUP_SSID "Deskbar-setup"
#define SETUP_MAGIC 0x5E7A9D0Bu
#define GOT_IP BIT0

static char s_ap_pass[9];
static const char *s_problem = "";
static volatile net_status_t s_status = NET_JOINING;
static bool s_setup_mode;
static int s_retries;
static EventGroupHandle_t s_ev;
#define s_ssid g_set.ssid
#define s_pass g_set.pass

// survives esp_restart(), cleared by a power cycle
static RTC_NOINIT_ATTR uint32_t s_setup_request;

// -- Wi-Fi events ------------------------------------------------------------
static void on_wifi(void *arg, esp_event_base_t base, int32_t id, void *data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START && !s_setup_mode) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED && !s_setup_mode) {
        xEventGroupClearBits(s_ev, GOT_IP);
        wifi_event_sta_disconnected_t *d = data;
        switch (d->reason) {
            case WIFI_REASON_AUTH_FAIL:
            case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
            case WIFI_REASON_HANDSHAKE_TIMEOUT:
            case WIFI_REASON_MIC_FAILURE:
                s_problem = "wrong password?";
                break;
            case WIFI_REASON_NO_AP_FOUND:
                s_problem = "network not found";
                break;
            default:
                s_problem = "keeps dropping";
        }
        ESP_LOGW(TAG, "Wi-Fi disconnected, reason %d", d->reason);
        if (++s_retries <= 5) {
            s_status = NET_JOINING;
            esp_wifi_connect();
        } else {
            s_status = NET_NO_WIFI;  // net_task retries every 15 s
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = data;
        ESP_LOGI(TAG, "on Wi-Fi as " IPSTR, IP2STR(&e->ip_info.ip));
        // A Mac asks deskbar.local for both kinds of address and waits 5 s for the second one,
        // so have one: it only works within your own Wi-Fi
        esp_netif_create_ip6_linklocal(e->esp_netif);
        s_retries = 0;
        s_problem = "";
        s_status = NET_ONLINE;
        xEventGroupSetBits(s_ev, GOT_IP);
        sched_online();
    }
}

static void net_task(void *arg) {
    for (int secs = 5;; secs += 5) {
        vTaskDelay(pdMS_TO_TICKS(5000));
        if (s_status == NET_ONLINE && !g_set.joined) {
            g_set.joined = true;
            settings_save();
        }
        // a Wi-Fi that has never worked is most likely a typing slip: back to the setup page
        if (!g_set.joined && secs >= 60) net_open_setup();
        if (s_status != NET_NO_WIFI || secs % 15) continue;
        s_retries = 0;
        s_status = NET_JOINING;
        esp_wifi_connect();
    }
}

// -- setup hotspot -----------------------------------------------------------
#define MAX_NETS 16
static char s_nets[MAX_NETS][33];
static bool s_locked[MAX_NETS];  // needs a password
static int s_n_nets;

static void scan_networks(void) {
    wifi_scan_config_t sc = {.show_hidden = false};
    if (esp_wifi_scan_start(&sc, true) != ESP_OK) return;
    uint16_t n = 24;
    wifi_ap_record_t *recs = calloc(n, sizeof(*recs));
    if (!recs) return;
    if (esp_wifi_scan_get_ap_records(&n, recs) == ESP_OK) {
        s_n_nets = 0;
        for (int i = 0; i < n && s_n_nets < MAX_NETS; i++) {  // already strongest first
            const char *name = (const char *)recs[i].ssid;
            if (!name[0] || !strcmp(name, SETUP_SSID)) continue;
            bool dup = false;
            for (int j = 0; j < s_n_nets; j++) dup |= !strcmp(s_nets[j], name);
            if (dup) continue;
            s_locked[s_n_nets] = recs[i].authmode != WIFI_AUTH_OPEN && recs[i].authmode != WIFI_AUTH_OWE;
            snprintf(s_nets[s_n_nets++], sizeof(s_nets[0]), "%s", name);
        }
    }
    free(recs);
}

static const char PAGE_HEAD[] =
    "<!doctype html><html><head><meta charset=utf-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'><title>Deskbar setup</title><style>"
    "body{font:16px -apple-system,system-ui,sans-serif;background:#0b0b0d;color:#f2f2f4;margin:0;padding:22px;max-width:460px}"
    "h1{font-size:22px;margin:0 0 4px}p{color:#9a9aa4;line-height:1.4}#o{margin-top:8px}label{display:block;margin:18px 0 6px;font-weight:600}"
    "input,select{width:100%;box-sizing:border-box;padding:12px;border-radius:10px;border:1px solid #33333a;background:#16161a;color:#fff;font-size:16px}"
    "button{margin-top:24px;width:100%;padding:14px;border:0;border-radius:12px;background:#f0a64a;color:#111;font-size:17px;font-weight:700}"
    "small{color:#8d8d96;display:block;margin-top:6px;line-height:1.35}a{color:#f0a64a}.err{color:#ff6b5e}"
    "details{margin-top:22px;color:#9a9aa4}summary{cursor:pointer}"
    "</style></head><body>";

#define ADD(...) len += snprintf(buf + len, len < cap ? cap - len : 0, __VA_ARGS__)

static void field(char *buf, int cap, int *at, const char *id, const char *label, const char *value, int max, const char *help) {
    char v[220];
    int len = *at;
    webform_escape(v, sizeof(v), value);
    ADD("<label for=%s>%s</label><input id=%s name=%s value=\"%s\" maxlength=%d autocapitalize=off spellcheck=false><small>%s</small>", id, label, id, id, v, max, help);
    *at = len;
}

static esp_err_t send_page(httpd_req_t *req, const char *error) {
    const int cap = 16 * 1024;
    char *buf = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM), tmp[220];
    if (!buf) return httpd_resp_send_500(req);
    int len = 0;
    ADD("%s<h1>Set up your bar</h1><p>You only do this once. After that the bar runs by itself.</p>", PAGE_HEAD);
    if (error) {
        webform_escape(tmp, sizeof(tmp), error);
        ADD("<p class=err>%s</p>", tmp);
    } else if (s_problem[0]) ADD("<p class=err>The bar couldn't join last time. Check the Wi-Fi password.</p>");
    ADD("<form method=post action=/save autocomplete=off><label for=pick>Wi-Fi network</label>"
        "<select id=pick name=pick onchange=\"o.hidden=!!this.value\">");
    bool listed = !s_ssid[0] && s_n_nets;
    for (int i = 0; i < s_n_nets; i++) {
        bool mine = !strcmp(s_nets[i], s_ssid);
        listed |= mine;
        webform_escape(tmp, sizeof(tmp), s_nets[i]);
        ADD("<option value=\"%s\"%s>%s</option>", tmp, mine ? " selected" : "", tmp);
    }
    webform_escape(tmp, sizeof(tmp), s_ssid);
    ADD("<option value=''%s>Another network...</option></select><div id=o%s><input name=ssid aria-label='Network name' placeholder='Network name' value=\"%s\" maxlength=32 autocapitalize=off spellcheck=false></div>",
        listed ? "" : " selected", listed ? " hidden" : "", tmp);
    ADD("<small><a href=/?scan=1>Look again</a>. The bar needs 2.4 GHz Wi-Fi.</small>"
        "<label for=pass>Wi-Fi password</label><input id=pass name=pass type=password maxlength=63><small>%s</small>",
        s_pass[0] ? "Leave empty to keep the saved password." : "Leave empty if the network has none.");
    field(buf, cap, &len, "town", "Your town", g_set.town, 39, "For the weather and the planes overhead.");
    field(buf, cap, &len, "team", "Football team", g_set.team, 39, "Any club or country.");
    field(buf, cap, &len, "speaker", "Google Home name", g_set.speaker, 39, "Only needed if you have more than one. Leave empty to use the first one found.");
    ADD("<label for=ics>Google Calendar link (optional)</label><input id=ics name=ics type=password maxlength=290>"
        "<small>%s In Google Calendar on a computer: Settings, your calendar, Integrate calendar, copy \"Secret address in iCal format\".</small>",
        g_set.ics[0] ? "Saved. Leave empty to keep it, or type a single - to remove it." : "Shows your events.");
    ADD("<label><input type=checkbox name=flip value=1 style='width:auto'%s> Lay the bar face down to start a focus session</label>"
        "<button>Save and start</button></form></body></html>", g_set.flip ? " checked" : "");
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_send(req, buf, len < cap ? len : cap - 1);
    free(buf);
    return err;
}

static esp_err_t page_get(httpd_req_t *req) {
    char q[16];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK && strstr(q, "scan=1")) scan_networks();
    return send_page(req, NULL);
}

static void restart_soon(void *arg) {
    vTaskDelay(pdMS_TO_TICKS(1500));
    esp_restart();
}

static esp_err_t save_post(httpd_req_t *req) {
    char *body = heap_caps_malloc(2048, MALLOC_CAP_SPIRAM);
    if (!body) return httpd_resp_send_500(req);
    int total = 0, want = (int)req->content_len;
    if (want >= 2048) {
        free(body);
        return send_page(req, "That was too long.");
    }
    while (total < want) {
        int r = httpd_req_recv(req, body + total, want - total);
        if (r <= 0) {
            free(body);
            return ESP_FAIL;
        }
        total += r;
    }
    body[total] = 0;
    settings_t n = g_set;
    char pass[65], ics[sizeof(n.ics)], flip[4];
    webform_value(body, "pick", n.ssid, sizeof(n.ssid));
    if (!n.ssid[0]) webform_value(body, "ssid", n.ssid, sizeof(n.ssid));
    webform_value(body, "pass", pass, sizeof(pass));
    webform_value(body, "town", n.town, sizeof(n.town));
    webform_value(body, "team", n.team, sizeof(n.team));
    webform_value(body, "speaker", n.speaker, sizeof(n.speaker));
    if (!n.town[0]) snprintf(n.town, sizeof(n.town), "%s", g_set.town);
    webform_value(body, "ics", ics, sizeof(ics));
    webform_value(body, "flip", flip, sizeof(flip));
    free(body);
    if (!n.ssid[0]) return send_page(req, "Pick your Wi-Fi network.");
    if (pass[0] && strlen(pass) < 8) return send_page(req, "Wi-Fi passwords are at least 8 characters.");
    bool keeps = g_set.pass[0] && !strcmp(n.ssid, g_set.ssid);
    for (int i = 0; i < s_n_nets; i++)
        if (!pass[0] && !keeps && s_locked[i] && !strcmp(s_nets[i], n.ssid)) return send_page(req, "That Wi-Fi needs its password.");
    if (!strncmp(ics, "webcal://", 9)) {
        char t[sizeof(ics)];
        snprintf(t, sizeof(t), "https://%.*s", (int)sizeof(t) - 9, ics + 9);
        snprintf(ics, sizeof(ics), "%s", t);
    }
    if (!strcmp(ics, "-")) n.ics[0] = 0;
    else if (ics[0] && !webform_is_ical(ics)) return send_page(req, "That calendar link only works in a browser. Copy the \"Secret address in iCal format\": it ends in basic.ics.");
    else if (ics[0]) snprintf(n.ics, sizeof(n.ics), "%s", ics);
    if (pass[0] || strcmp(n.ssid, g_set.ssid)) snprintf(n.pass, sizeof(n.pass), "%s", pass);
    n.flip = flip[0] == '1';
    if (strcmp(n.town, g_set.town)) n.place_ok = false;   // look the new one up
    if (strcmp(n.team, g_set.team)) n.team_id[0] = 0;
    if (strcmp(n.ssid, g_set.ssid) || strcmp(n.pass, g_set.pass)) n.joined = false;
    g_set = n;
    if (!settings_save()) return send_page(req, "Couldn't save on the bar. Try again.");
    char name[120], page[1500];
    webform_escape(name, sizeof(name), g_set.ssid);
    int len = snprintf(page, sizeof(page), "%s<h1>All set</h1><p>The bar is restarting and joining <b>%s</b>. You can close this page.</p>"
                       "<p>If it can't join, it comes back to this page by itself. To change something later, hold a finger on its screen.</p></body></html>", PAGE_HEAD, name);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_send(req, page, len);
    xTaskCreate(restart_soon, "restart", 2048, NULL, 5, NULL);
    return ESP_OK;
}

static esp_err_t redirect_get(httpd_req_t *req) {  // phones probing for a captive portal
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    return httpd_resp_send(req, NULL, 0);
}

// Answers every DNS question with 192.168.4.1 so phones show the setup page.
static void dns_task(void *arg) {
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(53), .sin_addr.s_addr = htonl(INADDR_ANY)};
    if (sock < 0 || bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        ESP_LOGE(TAG, "DNS socket failed");
        vTaskDelete(NULL);
    }
    uint8_t buf[512];
    for (;;) {
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        int n = recvfrom(sock, buf, sizeof(buf) - 16, 0, (struct sockaddr *)&from, &fl);
        if (n < 12 || (buf[2] & 0x80)) continue;  // too short, or not a query
        int q = 12;
        while (q < n && buf[q]) q += buf[q] + 1;
        q += 5;  // end of name, type, class
        if (q > n) continue;
        uint16_t qtype = (buf[q - 4] << 8) | buf[q - 3];
        buf[2] = 0x81;
        buf[3] = 0x80;
        buf[4] = 0, buf[5] = 1;                   // one question
        buf[6] = 0, buf[7] = qtype == 1 ? 1 : 0;  // one answer for A, none otherwise
        memset(buf + 8, 0, 4);
        int len = q;
        if (qtype == 1) {
            static const uint8_t ans[] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 30, 0, 4, 192, 168, 4, 1};
            memcpy(buf + len, ans, sizeof(ans));
            len += sizeof(ans);
        }
        sendto(sock, buf, len, 0, (struct sockaddr *)&from, fl);
    }
}

static void start_setup(void) {
    s_setup_mode = true;
    if (s_ssid[0] && !g_set.joined) s_problem = "Your Wi-Fi didn't let me in.";
    s_status = NET_SETUP;
    esp_netif_create_default_wifi_ap();
    esp_netif_create_default_wifi_sta();  // only for scanning
    snprintf(s_ap_pass, sizeof(s_ap_pass), "%08lu", (unsigned long)(esp_random() % 100000000UL));

    wifi_config_t ap = {0};
    memcpy(ap.ap.ssid, SETUP_SSID, strlen(SETUP_SSID));
    ap.ap.ssid_len = strlen(SETUP_SSID);
    memcpy(ap.ap.password, s_ap_pass, 8);
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
    ap.ap.max_connection = 3;
    ap.ap.channel = 6;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    ESP_ERROR_CHECK(esp_wifi_start());
    scan_networks();
    ESP_LOGI(TAG, "setup hotspot %s is open, %d networks nearby", SETUP_SSID, s_n_nets);

    httpd_handle_t srv = NULL;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    cfg.lru_purge_enable = true;
    cfg.max_open_sockets = 7;
    cfg.stack_size = 8192;
    if (httpd_start(&srv, &cfg) != ESP_OK) return;
    httpd_uri_t page = {.uri = "/", .method = HTTP_GET, .handler = page_get};
    httpd_uri_t save = {.uri = "/save", .method = HTTP_POST, .handler = save_post};
    httpd_uri_t rest = {.uri = "/*", .method = HTTP_GET, .handler = redirect_get};
    httpd_register_uri_handler(srv, &page);
    httpd_register_uri_handler(srv, &save);
    httpd_register_uri_handler(srv, &rest);
    xTaskCreate(dns_task, "dns", 3072, NULL, 4, NULL);
}

static void start_station(void) {
    esp_netif_t *sta = esp_netif_create_default_wifi_sta();
    esp_netif_set_hostname(sta, "deskbar");
    wifi_config_t w = {0};
    memcpy(w.sta.ssid, s_ssid, strlen(s_ssid));
    memcpy(w.sta.password, s_pass, strlen(s_pass));
    w.sta.threshold.authmode = s_pass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    w.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    w.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    w.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &w));
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    if (mdns_init() == ESP_OK) mdns_hostname_set("deskbar");  // finds the Google Home, and lets you open http://deskbar.local
    s_status = NET_JOINING;
    xTaskCreate(net_task, "net", 4096, NULL, 4, NULL);
}

void net_start(void) {
    s_ev = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_wifi, NULL);
    bool asked = s_setup_request == SETUP_MAGIC;
    s_setup_request = 0;
    if (asked || !s_ssid[0]) start_setup();
    else start_station();
}

net_status_t net_status(void) { return s_status; }
bool net_online(void) { return s_status == NET_ONLINE; }
const char *net_setup_ssid(void) { return SETUP_SSID; }
const char *net_setup_password(void) { return s_ap_pass; }
const char *net_wifi_problem(void) { return s_problem; }

void net_open_setup(void) {
    s_setup_request = SETUP_MAGIC;
    esp_restart();
}

bool net_setup_busy(void) {
    wifi_sta_list_t l = {0};
    return s_setup_mode && esp_wifi_ap_get_sta_list(&l) == ESP_OK && l.num > 0;
}
