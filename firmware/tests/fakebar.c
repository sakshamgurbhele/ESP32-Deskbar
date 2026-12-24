// A bar on this Mac, for working on the control centre: the same screens, settings and
// answers as the real one (webapi.c, screens.c, ...) behind a small local web server,
// with made-up weather, football and music. Only this Mac can reach it.
//   sh tests/fakebar.sh [port]      then open http://localhost:8790
#define _DARWIN_C_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <math.h>
#include <netinet/in.h>
#include <signal.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>
#undef W_OK                                   // the Mac has its own
#include "fake.h"
#include "cat.h"
#include "claude.h"
#include "focus.h"
#include "rules.h"

int64_t shim_us;
int shim_verbose;
static char *s_page = "web/out/index.html";
static int64_t ms_now(void) { return (int64_t)(clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000); }
static char *slurp(const char *p, size_t *n) {
    FILE *fp = fopen(p, "rb");
    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END);
    *n = (size_t)ftell(fp), rewind(fp);
    char *b = malloc(*n + 1);
    *n = fread(b, 1, *n, fp), b[*n] = 0;
    fclose(fp);
    return b;
}

static void sample(void) {                    // something on every page
    model_t *m = &f_model;
    int64_t now = time(NULL);
    time_t t = now;
    struct tm l;
    localtime_r(&t, &l);
    m->tz_offset = (int)l.tm_gmtoff;
    int64_t midnight = now - l.tm_hour * 3600 - l.tm_min * 60 - l.tm_sec;
    m->weather_ok = m->is_day = true, m->temp = 11, m->feels = 8, m->high = 13, m->low = 6, m->wind = 21, m->rain3h = 35, m->n_wx_days = 3;
    strcpy(m->sunrise, "08:10"), strcpy(m->sunset, "17:20"), strcpy(m->weather_icon, "partly"), strcpy(m->weather_label, "Partly cloudy");
    static const char *const D[] = {"Thu", "Fri", "Sat"}, *const I[] = {"rain", "clear", "partly"};
    for (int i = 0; i < 3; i++) strcpy(m->wx_days[i].day, D[i]), strcpy(m->wx_days[i].icon, I[i]), m->wx_days[i].high = 12 + i, m->wx_days[i].low = 4 + i, m->wx_days[i].rain = 80 - i * 30;
    m->cal_configured = true, m->n_events = 2;
    strcpy(m->events[0].title, "Team stand-up"), strcpy(m->events[0].location, "Online"), m->events[0].start = now + 3600, m->events[0].end = now + 5400;
    strcpy(m->events[1].title, "Dentist"), strcpy(m->events[1].location, "Main Street"), m->events[1].start = midnight + 86400 + 34200, m->events[1].end = midnight + 86400 + 36000;
    m->fb_ok = true, m->fb_next = (match_t){.valid = true, .home_score = -1, .away_score = -1, .home_rgb = 0x1c4fa1, .away_rgb = 0xb3202c, .start = midnight + 2 * 86400 + 72000, .league = "Premier Division", .home = "BAY", .away = "NOR", .home_name = "Bayside", .away_name = "Northgate", .home_id = "1", .away_id = "2", .state = "pre"};
    m->pl_ok = true, m->pl_count = 4, m->pl_radius = 25, strcpy(m->pl_source, "demo"), m->pl_near.valid = true, strcpy(m->pl_near.callsign, "SKY482"), strcpy(m->pl_near.airline, "Skylark Air"), strcpy(m->pl_near.from, "LIS"), strcpy(m->pl_near.to, "AMS");
    strcpy(m->pl_near.from_city, "Lisbon"), strcpy(m->pl_near.to_city, "Amsterdam"), strcpy(m->pl_near.dir, "NE"), m->pl_near.alt = 11400, m->pl_near.speed = 318, m->pl_near.bearing = 48, m->pl_near.track = 24, m->pl_near.dist = 4.2f;
    m->speaker = m->speaker_next = m->speaker_prev = m->speaker_seek = true, m->music_vol = .4f, m->music_dur = 214, m->music_pos = 60, m->music_at = ms_now(), m->music_art = 9;
    strcpy(m->music_where, "Kitchen speaker"), strcpy(m->music_app, "Music"), strcpy(m->music_title, "Slow Sun"), strcpy(m->music_artist, "The Example Band"), strcpy(m->music_state, "PLAYING");
    static uint32_t px[ART * ART];
    for (int y = 0; y < ART; y++)
        for (int x = 0; x < ART; x++) px[y * ART + x] = 0xff000000 | (hypotf(x - 70, y - 66) < 36 ? 0xffe7b0 : g_mix(0xffb36b, 0xb0305a, y / (float)ART));
    app_lock(0), scr_art(9, px, 0xe0713f), scr_model(m), app_unlock();
}

static void *screen(void *arg) {              // the bar's drawing loop
    (void)arg;
    env_t e = {.battery = 3.98f, .wifi = W_OK, .ap_name = "", .ap_pass = "", .ssid = "Home", .problem = ""};
    for (int64_t last = ms_now();;) {
        int64_t t = ms_now();
        app_lock(0);
        e.utc = time(NULL), e.ms = t;
        int day = (int)((e.utc + f_model.tz_offset) / 86400), done = focus_tick(t, day);
        if (done && g_prefs.pop_timer) scr_banner("focus", done == 1 ? "Nice work!" : "Break's over", "");
        e.claude = claude_look(t, day, e.utc);
        scr_touch(false, 0, 0), scr_rules(&e), scr_frame(&e, (t - last) / 1000.0f);
        app_unlock();
        last = t;
        usleep(40000);
    }
    return NULL;
}

static void reply(int c, int status, const char *type, const char *more, const void *body, size_t n) {
    char h[500];
    int k = snprintf(h, sizeof(h), "HTTP/1.1 %d X\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\nConnection: close\r\n%s\r\n", status, type, n, more);
    if (write(c, h, (size_t)k) < 0) return;
    for (size_t at = 0; at < n;) {
        ssize_t w = write(c, (const char *)body + at, n - at);
        if (w <= 0) return;
        at += (size_t)w;
    }
}
static const char *header(const char *head, const char *name, char *out, size_t n) {
    size_t k = strlen(name);
    out[0] = 0;
    for (const char *p = strstr(head, "\r\n"); p; p = strstr(p, "\r\n")) {
        p += 2;
        if (!strncasecmp(p, name, k) && p[k] == ':') return snprintf(out, n, "%.*s", (int)strcspn(p + k + 1 + strspn(p + k + 1, " "), "\r"), p + k + 1 + strspn(p + k + 1, " ")), out;
    }
    return out;
}
static void serve(int c) {
    static char req[16384], host[100], origin[100], cookie[600], own[8], len[16], buf[API_CAP];
    size_t got = 0;
    char *end = NULL;
    while (got < sizeof(req) - 1 && !end) {
        ssize_t r = read(c, req + got, sizeof(req) - 1 - got);
        if (r <= 0) return;
        got += (size_t)r, req[got] = 0, end = strstr(req, "\r\n\r\n");
    }
    if (!end) return;
    size_t want = (size_t)atoi(header(req, "Content-Length", len, sizeof(len)));
    char *body = end + 4;
    while (got < sizeof(req) - 1 && (size_t)(req + got - body) < want) {
        ssize_t r = read(c, req + got, sizeof(req) - 1 - got);
        if (r <= 0) return;
        got += (size_t)r, req[got] = 0;
    }
    char verb[8], path[200];
    if (sscanf(req, "%7s %199[^ ?]", verb, path) != 2) return;
    if (strncmp(path, "/api/", 5)) {
        const struct { const char *path, *file, *type; } F[] = {{"/", s_page, "text/html; charset=utf-8"}, {"/sim.wasm", "web/out/sim.wasm", "application/wasm"},
            {"/medium.ttf", "main/fonts/Montserrat-Medium.ttf", "font/ttf"}, {"/bold.ttf", "main/fonts/Montserrat-Bold.ttf", "font/ttf"}, {"/icon.png", "main/www/icon.png", "image/png"}};
        for (int i = 0; i < 5; i++)
            if (!strcmp(path, F[i].path)) {
                size_t n;
                char *b = slurp(F[i].file, &n);
                if (b) reply(c, 200, F[i].type, "", b, n), free(b);
                return;
            }
        reply(c, 404, "text/plain", "", "no", 2);
        return;
    }
    header(req, "Host", host, sizeof(host)), header(req, "Origin", origin, sizeof(origin)), header(req, "Cookie", cookie, sizeof(cookie)), header(req, "X-Deskbar", own, sizeof(own));
    *end = 0;
    static api_out_t o;
    o = (api_out_t){.body = buf, .cap = sizeof(buf)};
    api_in_t in = {.post = !strcmp(verb, "POST"), .path = path, .host = host, .origin = origin, .cookie = cookie, .own = own[0], .body = body, .ms = ms_now()};
    int saved = f.touched;
    f.todo = DO_NOTHING;
    if (!strcmp(path, "/api/speakers")) sleep(1);
    api_handle(&in, &o), api_save();
    if (in.post) printf("%s %s -> %d%s\n", path, !strcmp(path, "/api/login") ? "(code)" : body, o.status, f.touched != saved ? ", saved" : ""), fflush(stdout);
    if (f.todo) printf("the bar would now: %s\n", (const char *[]){"", "open setup", "turn the picture over", "go back", "show the code", "restart"}[f.todo]), fflush(stdout);
    char more[260] = "";
    if (o.cookie[0]) snprintf(more, sizeof(more), "Set-Cookie: %s\r\n", o.cookie);
    reply(c, o.status, o.type, more, o.body, o.len);
}

int main(int argc, char **argv) {
    int port = argc > 1 ? atoi(argv[1]) : 8790;
    size_t n;
    signal(SIGPIPE, SIG_IGN);
    snprintf(f_ip, sizeof(f_ip), "localhost");       // the name it answers to
    f_fixed = 482193;                                 // the code it "shows" is always this one
    if (!g_init((uint8_t *)slurp("main/fonts/Montserrat-Medium.ttf", &n), (uint8_t *)slurp("main/fonts/Montserrat-Bold.ttf", &n))) return 1;
    prefs_reset(), scr_init(arc4random()), sample(), api_load();
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at), pthread_attr_setstacksize(&at, 4 << 20);
    pthread_create(&th, &at, screen, NULL);
    int s = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    if (bind(s, (struct sockaddr *)&a, sizeof(a)) || listen(s, 16)) return perror("port"), 1;
    printf("a pretend bar: http://localhost:%d, its code is 482193\n", port), fflush(stdout);
    for (;;) {
        int c = accept(s, NULL, NULL);
        struct timeval tv = {.tv_sec = 3};
        if (c < 0) continue;
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        serve(c), close(c);
    }
}
