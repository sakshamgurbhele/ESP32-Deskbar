// The control centre's rules, without a network: who gets in, what may be changed.
#include "fake.h"
#include "claude.h"
#include "focus.h"
#include "rules.h"

int64_t shim_us;
int shim_verbose;
static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

static char s_cookie[200], s_buf[API_CAP];
static api_out_t O;
static int64_t s_ms = 100000;
static int ask4(bool post, const char *path, const char *body, const char *host, const char *origin, bool own) {
    api_in_t in = {.post = post, .path = path, .host = host, .origin = origin, .cookie = s_cookie, .own = own, .body = body ? body : "", .ms = s_ms};
    O = (api_out_t){.body = s_buf, .cap = sizeof(s_buf)};
    memset(s_buf, 'x', sizeof(s_buf));
    api_handle(&in, &O);
    s_buf[O.len < sizeof(s_buf) ? O.len : sizeof(s_buf) - 1] = 0;
    return O.status;
}
static int get(const char *path) { return ask4(false, path, NULL, "deskbar.local", "", false); }
static int post(const char *path, const char *body) { return ask4(true, path, body, "deskbar.local", "http://deskbar.local", true); }
static void take(void) { snprintf(s_cookie, sizeof(s_cookie), "theme=dark; %.*s", (int)strcspn(O.cookie, ";"), O.cookie); }   // what a browser sends back
static bool json(void) { cJSON *j = cJSON_Parse(s_buf); bool ok = cJSON_IsObject(j); cJSON_Delete(j); return ok; }
static double number(const char *a, const char *b) {
    cJSON *j = cJSON_Parse(s_buf), *k = cJSON_GetObjectItem(j, a);
    if (b) k = cJSON_GetObjectItem(k, b);
    double v = cJSON_IsNumber(k) ? k->valuedouble : cJSON_IsBool(k) ? cJSON_IsTrue(k) : -12345;
    cJSON_Delete(j);
    return v;
}
static const char *word(const char *a, const char *b) {
    static char o[400];
    cJSON *j = cJSON_Parse(s_buf), *k = cJSON_GetObjectItem(j, a);
    if (b) k = cJSON_GetObjectItem(k, b);
    snprintf(o, sizeof(o), "%s", cJSON_IsString(k) ? k->valuestring : "?");
    cJSON_Delete(j);
    return o;
}

static void pairing(void) {
    s_cookie[0] = 0;
    CHECK(get("/api/hello") == 200 && json() && number("paired", NULL) == 0);
    const char *shut[] = {"/api/state", "/api/now", "/api/live", "/api/cover", "/api/crest/0", "/api/speakers", "/api/nothing"};
    for (int i = 0; i < 7; i++) CHECK(get(shut[i]) == 401 && json());      // strangers get nothing, not even what exists
    CHECK(post("/api/set", "{\"pet\":1}") == 401 && g_prefs.pet == 0);
    CHECK(post("/api/do", "{\"do\":\"restart\"}") == 401 && f.todo == DO_NOTHING);
    CHECK(post("/api/code", "{}") == 401 && post("/api/logout", "{}") == 401);
    CHECK(post("/api/login", "{\"code\":\"000000\"}") == 401);               // no code was asked for

    f_fixed = 482193;
    CHECK(post("/api/pair", "{}") == 200 && scr_pairing() && f.awake);
    CHECK(!strstr(s_buf, "482193"));                                         // only the bar shows it
    CHECK(post("/api/login", "{\"code\":\"482194\"}") == 401 && !O.cookie[0]);
    CHECK(post("/api/login", "{\"code\":482193}") == 401);                   // a number isn't a code
    CHECK(post("/api/login", "{\"code\":\"\"}") == 401 && post("/api/login", "") == 401);
    CHECK(post("/api/login", "{\"code\":\"4821930\"}") == 401);
    CHECK(post("/api/login", "{\"code\":\"482193\"}") == 401);               // five wrong ones: this one's gone too
    s_ms += 10000;
    CHECK(post("/api/pair", "{}") == 200);
    s_ms += 121000;
    CHECK(post("/api/login", "{\"code\":\"482193\"}") == 401);               // too late
    CHECK(post("/api/pair", "{}") == 200);
    CHECK(post("/api/login", "{\"code\":\"482193\"}") == 200 && strstr(O.cookie, "HttpOnly") && strstr(O.cookie, "SameSite=Strict") && !scr_pairing());
    take();
    CHECK(get("/api/hello") == 200 && number("paired", NULL) == 1);
    CHECK(get("/api/state") == 200 && json());
    CHECK(post("/api/login", "{\"code\":\"482193\"}") == 401);               // a code works once

    // only a fingerprint is kept, and it survives a restart
    f.kept = 0, api_save();
    CHECK(f.kept == 1 && f_keep_n == 6 * 36);
    char *token = strstr(s_cookie, "deskbar=") + 8;
    CHECK(strlen(token) == 32 && !memmem(f_keep, f_keep_n, token, 16));
    api_save();
    CHECK(f.kept == 1);
    api_load();
    CHECK(get("/api/state") == 200);
    char was[200];
    strcpy(was, s_cookie);
    s_cookie[strlen(s_cookie) - 1] ^= 1;
    CHECK(get("/api/state") == 401);
    strcpy(s_cookie, "notdeskbar="), strcat(s_cookie, strstr(was, "deskbar=") + 8);
    CHECK(get("/api/state") == 401);
    strcpy(s_cookie, was);
}

static void doors(void) {                 // other sites, other names
    CHECK(ask4(false, "/api/hello", NULL, "evil.example", "", false) == 421);
    CHECK(ask4(false, "/api/state", NULL, "deskbar.local.evil.example", "", false) == 421);
    CHECK(ask4(false, "/api/state", NULL, "", "", false) == 421);
    CHECK(ask4(false, "/api/state", NULL, "192.168.1.23", "", false) == 200 && ask4(false, "/api/state", NULL, "deskbar.local:80", "", false) == 200);
    CHECK(ask4(true, "/api/set", "{\"pet\":1}", "deskbar.local", "http://evil.example", true) == 403);
    CHECK(ask4(true, "/api/set", "{\"pet\":1}", "deskbar.local", "null", true) == 403);
    CHECK(ask4(true, "/api/set", "{\"pet\":1}", "deskbar.local", "https://deskbar.local", true) == 403);
    CHECK(ask4(true, "/api/set", "{\"pet\":1}", "deskbar.local", "", false) == 403);      // a plain form on another site
    CHECK(g_prefs.pet == 0);
}

static void settings(void) {
    CHECK(post("/api/set", "{\"pet\":2,\"coat\":3,\"name\":\"Biscuit\",\"clock12\":true,\"bright_night\":35}") == 200);
    CHECK(g_prefs.pet == 2 && g_prefs.coat == 3 && !strcmp(g_prefs.name, "Biscuit") && g_prefs.clock12 == 1 && g_prefs.bright_night == 35 && f.touched);
    CHECK(post("/api/set", "{\"pages\":\"home,claude,music\",\"dots\":0}") == 200 && g_prefs.n == 3 && g_prefs.slot[S_CLAUDE] == 1 && g_prefs.slot[S_PLANES] < 0);
    CHECK(get("/api/state") == 200 && !strcmp(word("prefs", "pages"), "home,claude,music") && number("prefs", "pet") == 2);
    // all or nothing
    CHECK(post("/api/set", "{\"pet\":1,\"coat\":2,\"scene\":9}") == 400 && g_prefs.pet == 2 && g_prefs.coat == 3 && !strcmp(word("bad", NULL), "scene"));
    CHECK(post("/api/set", "{\"pages\":\"claude,music\"}") == 400 && g_prefs.n == 3);        // Home has to stay
    CHECK(post("/api/set", "{\"pages\":\"home,home\"}") == 400 && post("/api/set", "{\"pages\":\"home,kitchen\"}") == 400);
    CHECK(post("/api/set", "{\"pet\":1.5}") == 400 && post("/api/set", "{\"pet\":null}") == 400 && post("/api/set", "{\"pet\":-1}") == 400 && post("/api/set", "{\"wifi\":\"x\"}") == 400);
    CHECK(post("/api/set", "{\"pass\":\"x\"}") == 400 && post("/api/set", "{\"claude\":\"x\"}") == 400);   // not from here
    CHECK(post("/api/set", "[1]") == 400 && post("/api/set", "") == 400 && post("/api/set", "{\"a\":{\"b\":1}}") == 400 && post("/api/set", "{") == 400);
    char deep[2600];
    memset(deep, '[', sizeof(deep)), deep[sizeof(deep) - 1] = 0;
    CHECK(post("/api/set", deep) == 400);
    memset(deep, '{', sizeof(deep)), deep[sizeof(deep) - 1] = 0;
    CHECK(post("/api/set", deep) == 400 && post("/api/login", deep) == 401);
    // names that try something
    CHECK(post("/api/set", "{\"name\":\"<b>x</b>\"}") == 400 || !strchr(s_buf, '<'));
    CHECK(post("/api/set", "{\"town\":\"Cork </script>\"}") == 200 && !strcmp(f.town, "") && f.towns == 1 && get("/api/state") == 200 && !strchr(s_buf, '<') && !strcmp(word("set", "town"), "Cork </script>"));
    CHECK(post("/api/set", "{\"town\":\"\"}") == 400 && post("/api/set", "{\"town\":\"a\\nb\"}") == 400 && post("/api/set", "{\"town\":7}") == 400);
    char big[500];
    snprintf(big, sizeof(big), "{\"town\":\"%0100d\"}", 1);
    CHECK(post("/api/set", big) == 400);
    CHECK(post("/api/set", "{\"town\":\"Galway\",\"team\":\"\",\"speaker\":\"Kitchen speaker\",\"flip\":false}") == 200 && !strcmp(g_set.town, "Galway") && !g_set.team[0] && !strcmp(g_set.speaker, "Kitchen speaker") && !g_set.flip);
    int towns = f.towns;
    CHECK(post("/api/set", "{\"town\":\"Galway\"}") == 200 && f.towns == towns);              // the same again asks nobody
    // the calendar's link goes in and never comes out
    CHECK(post("/api/set", "{\"calendar\":\"https://calendar.google.com/calendar/u/0?cid=abc\"}") == 400 && strstr(s_buf, "basic.ics"));
    CHECK(post("/api/set", "{\"calendar\":\"webcal://example.com/private-123/basic.ics\"}") == 200 && !strcmp(g_set.ics, "https://example.com/private-123/basic.ics"));
    CHECK(get("/api/state") == 200 && number("set", "calendar") == 1 && !strstr(s_buf, "private-123"));
    CHECK(post("/api/set", "{\"calendar\":\"\"}") == 200 && !g_set.ics[0]);
    int prefs = f.prefs;
    CHECK(post("/api/set", "{\"radius\":40}") == 200 && f.prefs == prefs + 1 && post("/api/set", "{\"dots\":1}") == 200 && f.prefs == prefs + 1);
    // every setting at once, as "bring back a copy" sends it
    static char all[2600];
    char text_[PREFS_MAX];
    prefs_json(text_, sizeof(text_));
    snprintf(all, sizeof(all), "%s", text_);
    CHECK(post("/api/set", all) == 200);
}

static void doing(void) {
    prefs_reset(), scr_prefs();
    CHECK(post("/api/do", "{\"do\":\"show\",\"what\":\"weather\"}") == 200 && scr_now() == S_WEATHER);
    CHECK(post("/api/do", "{\"do\":\"show\",\"what\":\"kitchen\"}") == 400);
    CHECK(post("/api/set", "{\"pages\":\"home,weather\"}") == 200 && post("/api/do", "{\"do\":\"show\",\"what\":\"music\"}") == 400 && scr_now() == S_WEATHER);
    prefs_reset(), scr_prefs();
    CHECK(post("/api/do", "{\"do\":\"music\",\"what\":\"volume\",\"v\":7}") == 200 && f.music == M_VOLUME && f.music_v == 1);
    CHECK(post("/api/do", "{\"do\":\"music\",\"what\":\"dance\"}") == 400);
    CHECK(post("/api/do", "{\"do\":\"timer\",\"what\":\"minutes\",\"v\":40}") == 200 && focus_get(s_ms).minutes == 40);
    CHECK(post("/api/do", "{\"do\":\"timer\",\"what\":\"toggle\"}") == 200 && focus_get(s_ms + 60000).left == 39 * 60);
    CHECK(get("/api/now") == 200 && number("timer", "phase") == 1 && number("timer", "minutes") == 40);
    CHECK(post("/api/do", "{\"do\":\"timer\",\"what\":\"stop\"}") == 200 && focus_get(s_ms).phase == FOCUS_IDLE);
    CHECK(post("/api/do", "{\"do\":\"timer\",\"what\":\"minutes\",\"v\":0}") == 400);
    CHECK(post("/api/do", "{\"do\":\"pet\",\"what\":\"love\"}") == 200 && scr_now() == S_HOME && post("/api/do", "{\"do\":\"pet\",\"what\":\"fly\"}") == 400);
    CHECK(post("/api/do", "{\"do\":\"sleep\"}") == 200 && scr_asleep() && post("/api/do", "{\"do\":\"wake\"}") == 200 && !scr_asleep());
    CHECK(post("/api/do", "{\"do\":\"try\",\"what\":\"goal\"}") == 200 && post("/api/do", "{\"do\":\"try\",\"what\":\"x\"}") == 400);
    CHECK(post("/api/do", "{\"do\":\"turn\"}") == 200 && f.todo == DO_TURN && post("/api/do", "{\"do\":\"setup\"}") == 200 && f.todo == DO_SETUP && post("/api/do", "{\"do\":\"restart\"}") == 200 && f.todo == DO_RESTART);
    g_prefs.pet = 3;
    CHECK(post("/api/do", "{\"do\":\"reset\"}") == 200 && g_prefs.pet == 0);
    CHECK(post("/api/do", "{}") == 400 && post("/api/do", "{\"do\":\"format\"}") == 400);
}

static void looking(void) {
    strcpy(f_model.music_title, "A \"loud\" one \\ </script>"), f_model.speaker = true, f_model.music_art = 77, strcpy(f_model.music_state, "PLAYING"), f_model.music_pos = 10, f_model.music_at = s_ms - 5000;
    f_model.temp = 9, f_model.weather_ok = true;
    app_lock(0), scr_model(&f_model), app_unlock();
    CHECK(get("/api/now") == 200 && json() && !strcmp(word("music", "title"), f_model.music_title) && number("music", "pos") == 15 && number("weather", "temp") == 9);
    double rev = number("rev", NULL);
    app_lock(0), scr_model(&f_model), app_unlock();
    CHECK(get("/api/now") == 200 && number("rev", NULL) == rev + 1);
    CHECK(get("/api/live") == 200 && !memcmp(s_buf, "DBL1", 4) && !strcmp(O.type, "application/octet-stream"));
    uint32_t head[3];
    memcpy(head, s_buf + 4, 12);
    CHECK(head[1] == sizeof(model_t) && O.len == head[0] + head[1] + head[2] && !memcmp(s_buf + head[0], &f_model, sizeof(f_model)));
    CHECK(get("/api/cover") == 404);
    static uint32_t px[ART * ART];
    for (int i = 0; i < ART * ART; i++) px[i] = 0xff204060;
    app_lock(0), scr_art(77, px, 0x204060), app_unlock();
    CHECK(get("/api/cover") == 200 && O.len == 8 + ART * ART * 4 && O.len < API_CAP && *(uint32_t *)s_buf == 77);
    CHECK(get("/api/crest/0") == 404 && get("/api/crest/99") == 404 && get("/api/crest/-1") == 404);
    app_lock(0), scr_crest(3, "83", px, px), app_unlock();
    CHECK(get("/api/crest/3") == 200 && !strcmp(s_buf, "83") && O.len == 12 + (CREST * CREST + CREST_S * CREST_S) * 4);
    CHECK(get("/api/speakers") == 200 && json() && strstr(s_buf, "[\"Kitchen speaker\",\"Living room \\\"big\\\" one\",\"Bedroom\"]"));
    CHECK(get("/api/nothing") == 404);
}

static void guests(void) {                // seven browsers, six places; and leaving
    char first[200];
    strcpy(first, s_cookie);
    CHECK(post("/api/code", "{}") == 200 && !strcmp(word("code", NULL), "482193"));          // for the bar's other address
    s_cookie[0] = 0;
    s_cookie[0] = 0, s_ms += 20000;
    CHECK(post("/api/pair", "{}") == 200 && post("/api/login", "{\"code\":\"482193\"}") == 200);   // and somebody else's
    take();
    CHECK(get("/api/state") == 200 && number("bar", "guests") == 2);
    for (int i = 0; i < 4; i++) {
        s_ms += 20000, f_fixed = 100000 + i;
        char b[40];
        snprintf(b, sizeof(b), "{\"code\":\"%u\"}", (unsigned)f_fixed);
        s_cookie[0] = 0;
        CHECK(post("/api/pair", "{}") == 200 && post("/api/login", b) == 200);
        take();
    }
    CHECK(get("/api/state") == 200 && number("bar", "guests") == 6);
    char last[200];
    strcpy(last, s_cookie), strcpy(s_cookie, first);
    CHECK(get("/api/state") == 200);
    s_ms += 20000, f_fixed = 7;
    s_cookie[0] = 0;
    CHECK(post("/api/pair", "{}") == 200 && post("/api/login", "{\"code\":\"000007\"}") == 200);
    strcpy(s_cookie, first);
    CHECK(get("/api/state") == 401);                                         // the oldest made room
    strcpy(s_cookie, last);
    CHECK(get("/api/state") == 200 && post("/api/logout", "{}") == 200 && strstr(O.cookie, "Max-Age=0") && get("/api/state") == 401);
    // somebody guessing: three codes' worth, then it goes quiet
    for (int k = 0; k < 3; k++) {
        s_ms += 20000, f_fixed = 555555;
        CHECK(post("/api/pair", "{}") == 200);
        for (int i = 0; i < 5; i++) CHECK(post("/api/login", "{\"code\":\"111111\"}") == 401);
        CHECK(post("/api/login", "{\"code\":\"555555\"}") == 401);
    }
    s_ms += 20000;
    CHECK(post("/api/pair", "{}") == 429);
    api_pair(s_ms);                                                           // the bar itself always may
    CHECK(post("/api/login", "{\"code\":\"555555\"}") == 200);
    take();
    s_ms += 300000;
    // four guesses at each code count together too
    int guessed = 0;
    for (int k = 0; k < 40; k++) {
        s_ms += 9000;
        if (post("/api/pair", "{}") == 429) continue;
        for (int i = 0; i < 4; i++) guessed += post("/api/login", "{\"code\":\"111111\"}") == 401;
    }
    CHECK(guessed <= 32);
    s_ms += 700000;
    int shown = 0;                                                            // nor may anybody keep the code on the screen
    for (int k = 0; k < 20; k++) s_ms += 9000, shown += post("/api/pair", "{}") == 200;
    CHECK(shown <= 6);
    s_ms += 700000;
    // one phone under the bar's two addresses is one browser, and forgets under both
    char mine[200], number_[200];
    strcpy(mine, s_cookie);
    double many = get("/api/state") == 200 ? number("bar", "guests") : 0;
    s_cookie[0] = 0, f_fixed = 31;
    CHECK(post("/api/pair", "{}") == 200 && post("/api/login", "{\"code\":\"000031\"}") == 200);
    take(), strcpy(number_, s_cookie), f_fixed = 32;
    CHECK(post("/api/code", "{}") == 200);
    s_cookie[0] = 0;
    CHECK(post("/api/login", "{\"code\":\"000032\"}") == 200);
    take();
    CHECK(get("/api/state") == 200 && number("bar", "guests") <= many + 1);
    strcpy(s_cookie, number_);
    CHECK(get("/api/state") == 401);
    strcpy(s_cookie, mine);
    s_ms += 20000;
    CHECK(post("/api/pair", "{}") == 200);
    CHECK(get("/api/state") == 200 && post("/api/do", "{\"do\":\"forget\"}") == 200 && get("/api/state") == 401);
}

int main(void) {
    static uint8_t *font[2];
    const char *name[] = {"main/fonts/Montserrat-Medium.ttf", "main/fonts/Montserrat-Bold.ttf"};
    for (int i = 0; i < 2; i++) {
        FILE *fp = fopen(name[i], "rb");
        fseek(fp, 0, SEEK_END);
        long n = ftell(fp);
        rewind(fp), font[i] = malloc(n);
        CHECK(fread(font[i], 1, n, fp) == (size_t)n);
        fclose(fp);
    }
    CHECK(g_init(font[0], font[1]));
    prefs_reset(), scr_init(1), claude_reset(), scr_model(&f_model);
    static env_t e = {.utc = 1798020000, .ap_name = "", .ap_pass = "", .ssid = "", .problem = "", .claude = {.five = {-1, 0}, .week = {-1, 0}}};
    e.ms = s_ms, scr_rules(&e), scr_frame(&e, .04f);
    pairing(), doors(), settings(), doing(), looking(), guests();
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
