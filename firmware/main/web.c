// Carries the control centre: the page itself (web/, packed into www/) and its
// questions, which webapi.c answers. Runs beside the drawing, below everything else.
#include "web.h"

#include <stdio.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "mdns.h"
#include "nvs.h"
#include "webapi.h"

#define FILE_(n) extern const uint8_t n[] asm("_binary_" #n "_start"), n##_END[] asm("_binary_" #n "_end")
FILE_(index_html_gz);
FILE_(sim_wasm_gz);
FILE_(icon_png);
FILE_(Montserrat_Medium_ttf);
FILE_(Montserrat_Bold_ttf);
static const struct { const char *path, *type; const uint8_t *from, *to; bool gz, keep; } FILES[] = {
    {"/", "text/html; charset=utf-8", index_html_gz, index_html_gz_END, true, false},
    {"/sim.wasm", "application/wasm", sim_wasm_gz, sim_wasm_gz_END, true, true},   // the page asks with ?v=..., new ones have another name
    {"/medium.ttf", "font/ttf", Montserrat_Medium_ttf, Montserrat_Medium_ttf_END, false, true},
    {"/bold.ttf", "font/ttf", Montserrat_Bold_ttf, Montserrat_Bold_ttf_END, false, true},
    {"/icon.png", "image/png", icon_png, icon_png_END, false, true},
};
#define BODY_MAX 2600                    // every setting at once fits

static const char *TAG = "web";
static char *s_buf, *s_body;             // one request at a time
static char s_etag[20];

void api_random(void *to, size_t n) { esp_fill_random(to, n); }
bool api_keep(const void *data, size_t n) {
    nvs_handle_t h;
    if (nvs_open("web", NVS_READWRITE, &h) != ESP_OK) return false;
    bool ok = nvs_set_blob(h, "guests", data, n) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}
size_t api_kept(void *data, size_t n) {
    nvs_handle_t h;
    if (nvs_open("web", NVS_READONLY, &h) != ESP_OK) return 0;
    if (nvs_get_blob(h, "guests", data, &n) != ESP_OK) n = 0;
    nvs_close(h);
    return n;
}

static void header(httpd_req_t *r, const char *name, char *out, size_t n) {
    out[0] = 0;
    if (httpd_req_get_hdr_value_str(r, name, out, n) != ESP_OK) out[0] = 0;
}
static const char *status(int s) {
    return s == 200 ? "200 OK" : s == 400 ? "400 Bad Request" : s == 401 ? "401 Unauthorized" : s == 403 ? "403 Forbidden" : s == 404 ? "404 Not Found" :
           s == 413 ? "413 Content Too Large" : s == 421 ? "421 Misdirected Request" : s == 429 ? "429 Too Many Requests" : s == 503 ? "503 Service Unavailable" : "500 Internal Server Error";
}
static void safe(httpd_req_t *r) {
    httpd_resp_set_hdr(r, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(r, "X-Frame-Options", "DENY");
    httpd_resp_set_hdr(r, "Referrer-Policy", "no-referrer");
}

static esp_err_t file(httpd_req_t *r) {
    char host[80], had[24];
    header(r, "Host", host, sizeof(host));
    if (!api_host_ok(host)) {            // found it under the router's name for it: carry on at its number
        bar_status_t b;
        char to[40];
        app_status(&b);
        snprintf(to, sizeof(to), "http://%s/", b.ip);
        httpd_resp_set_status(r, "302 Found");
        httpd_resp_set_hdr(r, "Location", to);
        return httpd_resp_send(r, NULL, 0);
    }
    size_t n = strcspn(r->uri, "?");
    for (size_t i = 0; i < sizeof(FILES) / sizeof(FILES[0]); i++) {
        if (strlen(FILES[i].path) != n || strncmp(FILES[i].path, r->uri, n)) continue;
        safe(r);
        httpd_resp_set_type(r, FILES[i].type);
        httpd_resp_set_hdr(r, "Cache-Control", FILES[i].keep ? "max-age=31536000, immutable" : "no-cache");
        httpd_resp_set_hdr(r, "ETag", s_etag);
        header(r, "If-None-Match", had, sizeof(had));
        if (!strcmp(had, s_etag)) {
            httpd_resp_set_status(r, "304 Not Modified");
            return httpd_resp_send(r, NULL, 0);
        }
        if (FILES[i].gz) httpd_resp_set_hdr(r, "Content-Encoding", "gzip");
        return httpd_resp_send(r, (const char *)FILES[i].from, FILES[i].to - FILES[i].from);
    }
    httpd_resp_set_status(r, "302 Found");
    httpd_resp_set_hdr(r, "Location", "/");
    return httpd_resp_send(r, NULL, 0);
}

static esp_err_t api(httpd_req_t *r) {
    static char host[80], origin[96], cookie[600], own[4], path[48];
    static api_out_t out;
    out = (api_out_t){.status = 200, .type = "application/json", .body = s_buf, .cap = API_CAP};
    int got = 0;
    if (r->content_len > BODY_MAX) {
        httpd_resp_set_status(r, status(413));
        httpd_resp_send(r, NULL, 0);
        return ESP_FAIL;                 // hangs up instead of reading it all
    }
    int64_t from = esp_timer_get_time();
    while (got < (int)r->content_len) {  // it answers one at a time: nobody may dawdle
        if (esp_timer_get_time() - from > 8000000) return ESP_FAIL;
        int k = httpd_req_recv(r, s_body + got, r->content_len - got);
        if (k == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (k <= 0) return ESP_FAIL;
        got += k;
    }
    s_body[got] = 0;
    header(r, "Host", host, sizeof(host)), header(r, "Origin", origin, sizeof(origin)), header(r, "Cookie", cookie, sizeof(cookie)), header(r, "X-Deskbar", own, sizeof(own));
    snprintf(path, sizeof(path), "%.*s", (int)strcspn(r->uri, "?"), r->uri);
    api_in_t in = {.post = r->method == HTTP_POST, .path = path, .host = host, .origin = origin, .cookie = cookie, .own = own[0], .body = s_body, .ms = esp_timer_get_time() / 1000};
    api_handle(&in, &out);
    memset(s_body, 0, got);              // it may have been a private link
    safe(r);
    httpd_resp_set_status(r, status(out.status));
    httpd_resp_set_type(r, out.type);
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    if (out.cookie[0]) httpd_resp_set_hdr(r, "Set-Cookie", out.cookie);
    return httpd_resp_send(r, out.body, out.len);
}

static httpd_handle_t srv;
static void check(void *arg) {           // on the web task, like a real visitor's question
    static const char *const P[] = {"now", "state", "live", "cover", "crest/11", "speakers"};
    static api_out_t out;
    for (int i = 0; i < 6 && s_buf; i++) {
        char path[24];
        snprintf(path, sizeof(path), "/api/%s", P[i]);
        int64_t t = esp_timer_get_time();
        out = (api_out_t){.status = 200, .body = s_buf, .cap = API_CAP};
        api_in_t in = {.path = path, .host = "deskbar.local", .origin = "", .cookie = "", .body = "", .ms = t / 1000, .inside = true};
        api_handle(&in, &out);
        printf("WEB %s %d, %u bytes, %.1f ms\n", P[i], out.status, (unsigned)out.len, (esp_timer_get_time() - t) / 1000.0);
    }
    printf("WEB done\n");
}
void web_check(void) {
    if (!srv || httpd_queue_work(srv, check, NULL) != ESP_OK) printf("WEB done: it isn't running\n");
}

void web_start(void) {
    httpd_config_t c = HTTPD_DEFAULT_CONFIG();
    c.task_priority = 2, c.core_id = 0;
    c.stack_size = 10 * 1024, c.task_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;   // so it must never touch flash: settings_touch()
    c.max_open_sockets = 5, c.lru_purge_enable = true, c.backlog_conn = 4;
    c.uri_match_fn = httpd_uri_match_wildcard;
    c.max_uri_handlers = 4, c.max_resp_headers = 9;
    api_load();
    s_buf = heap_caps_malloc(API_CAP, MALLOC_CAP_SPIRAM), s_body = heap_caps_malloc(BODY_MAX + 1, MALLOC_CAP_SPIRAM);
    if (!s_buf || !s_body) return;
    snprintf(s_etag, sizeof(s_etag), "\"%.12s\"", esp_app_get_elf_sha256_str());
    esp_err_t err = httpd_start(&srv, &c);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "no control centre: %s", esp_err_to_name(err));
        return;
    }
    static const httpd_uri_t U[] = {{.uri = "/api/*", .method = HTTP_GET, .handler = api}, {.uri = "/api/*", .method = HTTP_POST, .handler = api}, {.uri = "/*", .method = HTTP_GET, .handler = file}};
    for (int i = 0; i < 3; i++) httpd_register_uri_handler(srv, &U[i]);
    mdns_service_add("Deskbar", "_http", "_tcp", 80, NULL, 0);
}
void web_pair(void) { api_pair(esp_timer_get_time() / 1000); }
void web_tick(void) { api_save(); }
