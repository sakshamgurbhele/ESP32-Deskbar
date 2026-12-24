// Draws the bar's screens on the Mac as PPM pictures, to check them by eye.
//   build-host/draw <folder> <live downloads folder>
#define _DARWIN_C_SOURCE
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cat.h"
#include "claude.h"
#include "critter.h"
#include "rules.h"
#include "feeds.h"
#include "focus.h"
#include "gfx.h"
#include "screens.h"
#include "picture.h"
#include "prefs.h"
static char *slurp(const char *p) { FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(1); } fseek(f, 0, 2); long n = ftell(f); rewind(f); char *b = malloc(n + 1); b[fread(b, 1, n, f)] = 0; fclose(f); return b; }
static const char *dir;
static void save(const char *n) { char p[300]; snprintf(p, 300, "%s/%s.ppm", dir, n); FILE *f = fopen(p, "wb"); fprintf(f, "P6 %d %d 255\n", GW, GH); for (int i = 0; i < GW * GH; i++) { fputc(g_px[i] >> 16 & 255, f); fputc(g_px[i] >> 8 & 255, f); fputc(g_px[i] & 255, f); } fclose(f); }
void app_music(music_cmd_t c, float v) { (void)c, (void)v; }
static bool square(const char *path, int n, uint32_t *out) {
    FILE *f = fopen(path, "rb");
    static uint8_t d[1 << 21];
    pic_t p;
    if (!f) return false;
    int len = (int)fread(d, 1, sizeof(d), f);
    fclose(f);
    if (!pic_open(d, len, n, &p)) return false;
    pic_square(&p, n, out), pic_close(&p);
    return true;
}
void app_do(todo_t t) { (void)t; }
bool app_qr(const char *t, uint8_t *b, int max, int *size) { (void)t; *size = 29; for (int i = 0; i < 841 && i < max; i++) b[i] = (i * 7919 >> 3) & 1; return true; }
static env_t E = {.battery = 4.0f, .wifi = W_OK, .ap_name = "Deskbar-setup", .ap_pass = "12345678", .ssid = "", .problem = ""};
static claude_limit_t s_five = {-1, 0}, s_week = {-1, 0};
static bool told(uint32_t id, char kind, const char *project, int64_t t, int64_t now, int day) {
    claude_msg_t m = {.session = id << 8, .kind = kind, .t = t, .five = s_five, .week = s_week};
    snprintf(m.project, sizeof(m.project), "%s", project);
    return claude_event(&m, now, day);
}
static void run(float secs) { for (float t = 0; t < secs; t += .05f) { E.ms += 50; E.claude = claude_look(E.ms, 1, E.utc); scr_rules(&E); scr_frame(&E, .05f); } }
int main(int c, char **v) {
    if (c < 3) return 2;
    dir = v[1];
    prefs_reset();
    g_init((uint8_t *)slurp("main/fonts/Montserrat-Medium.ttf"), (uint8_t *)slurp("main/fonts/Montserrat-Bold.ttf"));
    static model_t m;
    char tz[40], lg[24], p[300];
#define F(n) (snprintf(p, 300, "%s/%s.json", v[2], n), slurp(p))
    E.utc = 1798020000 - 3 * 3600 - 1800;  // 23 Dec 2026, late morning
    feed_weather(F("weather"), &m, tz, sizeof(tz));
    feed_fixtures(F("all_fix"), false, &m, lg, sizeof(lg)); feed_fixtures(F("all_res"), true, &m, lg, sizeof(lg)); feed_table(F("table"), "83", &m);
    double la, lo; feed_planes(F("planes"), &m, &la, &lo); m.fb_ok = true; m.pl_radius = 25; strcpy(m.pl_source, "adsb.fi");
    strcpy(m.pl_near.from, "DUB"); strcpy(m.pl_near.to, "LPL"); strcpy(m.pl_near.from_city, "Dublin"); strcpy(m.pl_near.to_city, "Liverpool");
    strcpy(m.holidays[0].title, "Christmas Day"); m.holidays[0].start = 1798156800; strcpy(m.holidays[1].title, "St. Stephen's Day"); m.holidays[1].start = 1798243200; m.n_holidays = 2;
    scr_init(5); scr_model(&m); run(9); save("1home");
    E.utc += 5 * 3600 - 600; strcpy(m.weather_icon, "partly"); scr_model(&m); run(4); cat_do(CAT_RUN, 0); run(1.2f); save("2day");
    E.utc += 16500; strcpy(m.weather_icon, "clear"); scr_model(&m); run(8); save("2sunset");
    E.utc += 6 * 3600 - 16500; strcpy(m.weather_icon, "rain"); strcpy(m.weather_label, "Rain"); scr_model(&m); run(3); cat_do(CAT_SLEEP, 90); run(6); save("3night");
    E.utc -= 9 * 3600; strcpy(m.weather_icon, "partly"); scr_model(&m);
    scr_go(S_WEATHER); run(1); save("4weather");
    scr_go(S_FOOTBALL); run(1); save("5nocrests");
    static uint32_t big[CREST * CREST], little[CREST_S * CREST_S], art[ART * ART];
    for (int i = -2, slot = 0; i < m.fb_table_n; i++) {  // crests saved as <downloads>/../pics/<team id>.png
        const char *id = i == -2 ? m.fb_next.home_id : i == -1 ? m.fb_next.away_id : m.fb_table[i].id;
        snprintf(p, 300, "%s/../pics/%s.png", v[2], id);
        if (square(p, CREST, big) && square(p, CREST_S, little)) scr_crest(slot++, id, big, little);
    }
    run(1); save("5football");
    scr_go(S_CALENDAR); run(1); save("6holidays");
    m.cal_configured = true; m.n_events = 4;
    const char *T[] = {"Team stand-up", "Dentist", "Dinner with friends", "Flight to London"}, *L[] = {"Online", "Main Street", "Temple Bar", "Dublin Airport"};
    for (int i = 0; i < 4; i++) { snprintf(m.events[i].title, 48, "%s", T[i]); snprintf(m.events[i].location, 32, "%s", L[i]); m.events[i].start = E.utc - 600 + i * 36000; m.events[i].end = m.events[i].start + 3600; }
    scr_model(&m); run(1); save("7calendar");
    scr_go(S_PLANES); run(2.5f); save("8planes");
    E.mic = true; for (int i = 0; i < 14; i++) E.band[i] = .95f * expf(-i * .13f) * (.7f + .3f * sinf(i * 2.1f));
    scr_go(S_MUSIC); run(1); save("9listening");
    m.speaker = m.music_bt = m.speaker_next = m.speaker_prev = true; strcpy(m.music_state, "PLAYING"); strcpy(m.music_app, "Bluetooth Audio"); strcpy(m.music_where, "Kitchen speaker"); m.music_vol = .19f;
    scr_model(&m); run(1); save("9bluetooth");
    m.music_bt = false; m.speaker_seek = true; strcpy(m.music_app, "Spotify"); m.music_dur = 214, m.music_pos = 83, m.music_at = E.ms, m.music_art = 5;
    strcpy(m.music_state, "PLAYING"); strcpy(m.music_title, "Blinding Lights"); strcpy(m.music_artist, "The Weeknd"); strcpy(m.music_where, "Kitchen speaker"); m.music_vol = .45f;
    scr_model(&m); run(1); save("Anocover");
    if (square("build-host/pics/cover.jpg", ART, art)) scr_art(5, art, pic_tint(art, ART));
    strcpy(m.music_title, "Slow Sun"), strcpy(m.music_artist, "The Example Band"), scr_model(&m); run(1); save("Amusic");
    strcpy(m.music_title, "A song with a really very long name (Remastered 2019)"), strcpy(m.music_state, "PAUSED"), m.music_muted = true; scr_model(&m); run(1); save("Apaused");
    m.music_muted = false; scr_model(&m);
    scr_go(S_FOCUS); run(1); save("Bfocus"); focus_toggle(E.ms); E.ms += 540000; run(1); save("Crunning");
    scr_banner("goal", "GOAL! Barcelona", "Espanyol 0 - 1 Barcelona"); run(1.2f); save("Dgoal");
    run(9); scr_go(S_WEATHER); scr_touch(true, 500, 80); scr_touch(true, 480, 80); scr_touch(true, 300, 80); run(.05f); save("Eslide"); scr_touch(false, 0, 0);
    scr_go(S_WEATHER); run(1); for (int k = 0; k < 30; k++) scr_touch(true, 300, 80), run(.05f); save("Emenu"); scr_touch(false, 0, 0); scr_touch(true, 540, 20); scr_touch(false, 0, 0); run(1);
    // Claude: alone, then with the laptop
    m.speaker = false; scr_model(&m); focus_stop();
    scr_go(S_CLAUDE); run(3); save("Ja"); run(6); save("Jb"); run(7); save("Jc"); run(9); save("Jd"); run(8); save("Je");
    int64_t T0 = 1000;
    s_five = (claude_limit_t){44, E.utc + 6600}, s_week = (claude_limit_t){92, E.utc + 90000};
    told(0, 'L', "", 900, E.ms, 1); run(2); save("Jf_limits");
    told(1, 'S', "deskbar", T0, E.ms, 1); run(3); save("Ka_hello");
    told(1, 'P', "deskbar", T0 += 5000, E.ms, 1); run(.5f); save("Kb_start"); run(4); told(2, 'P', "website", T0, E.ms, 1); told(1, 'b', "deskbar", T0 += 5000, E.ms, 1); run(90); save("Kc_work");
    told(1, 'A', "deskbar", T0 += 5000, E.ms, 1); run(2.2f); save("Kd_ask"); run(.35f); save("Ke_ask");
    told(1, 'T', "deskbar", T0 += 5000, E.ms, 1); run(3); told(2, 'E', "website", T0 += 5000, E.ms, 1); told(1, 'D', "deskbar", T0 += 5000, E.ms, 1); run(1.6f); save("Kf_done");
    told(1, 'O', "deskbar", T0 += 5000, E.ms, 1); run(2); save("Kg_oops"); s_five.left = 0, s_week.left = 21; told(1, 'F', "deskbar", T0 += 100, E.ms, 1); run(6); save("Kg_limit");
    static const int DAYS[] = {1, 3, 5};
    for (int i = 0; i < 3; i++) {
        char name[16];
        s_week = (claude_limit_t){0, E.utc + DAYS[i] * 86400}, told(1, 'F', "deskbar", T0 += 100, E.ms, 1), run(1);
        snprintf(name, sizeof(name), "Kg_week%d", DAYS[i]), save(name);
    }
    s_five.left = 12, s_week = (claude_limit_t){21, E.utc + 90000};
    told(1, 'P', "deskbar", T0 += 5000, E.ms, 1); run(1); scr_go(S_WEATHER); run(1); save("Kh_line");
    scr_banner("claude", "Claude needs you", "deskbar"); run(1.5f); save("Ki_banner"); run(9);
    scr_event(m.events[1].start = E.utc + 540); m.events[1].end = E.utc + 5000; scr_model(&m); run(.2f); save("La_slide"); run(1.5f); save("Lb_event"); scr_event(0); run(12); save("Lc_after");
    int64_t keep = E.utc; claude_reset(); E.utc += 86400 - (E.utc % 86400) - 1800; E.ms += 100000; run(2); save("Ma_night"); run(9); save("Mb_night");
    rules_reset(); E.utc = keep; run(3); save("Mc_awake");
    E.wifi = W_SETUP; E.ssid = "x"; run(1); save("Fagain"); E.ssid = ""; run(1); save("Fsetup");
    static model_t none;
    E.ssid = "Example home", E.problem = "wrong password?", E.wifi = W_LOST; scr_model(&none); scr_go(S_HOME); run(6); save("Gwrong");
    E.wifi = W_JOINING, E.utc = 0; run(1); save("Hjoining");
    // tilting and shaking it
    E.wifi = W_OK, E.utc = keep, E.problem = "", rules_reset(), claude_reset(), scr_model(&m);
    for (int k = 0; k < 2; k++) {
        const char *who = k ? "Q" : "P";
        char n[16];
#define SNAP(l) (snprintf(n, sizeof(n), "%s%s", who, l), save(n))
        scr_pick(k ? S_CLAUDE : S_HOME), E.slope = 0; run(3);
        E.slope = -.6f; run(2); E.slope = 0; run(3);
        E.slope = .14f; run(1.3f); SNAP("a_walk"); E.slope = .24f; run(.8f); SNAP("b_run");
        E.slope = .4f; run(.45f); SNAP("c_slide"); run(3); SNAP("d_end"); E.slope = -.45f; run(.7f); SNAP("e_slide");
        E.slope = 0; run(.75f); SNAP("f_shake"); run(2); E.shook = true; run(.04f); E.shook = false; run(1); SNAP("g_dizzy"); run(4);
    }
    // a knock on the desk
    scr_pick(S_HOME); run(1); cat_do(CAT_SLEEP, 90); run(4); save("Sa_nap"); E.knock = true; run(.04f); E.knock = false; run(.25f); save("Sb_up"); run(1); save("Sc_look");
    cat_do(CAT_SIT, 60); run(3); E.knock = true; run(.04f); E.knock = false; run(.2f); save("Sd_sit"); run(1.4f); save("Se_back");
    scr_pick(S_CLAUDE); run(3); while (critter_act() != CR_LOOK) run(.1f);
    E.knock = true; run(.04f); E.knock = false; run(.35f); save("Sf_claude");
    int64_t day = E.utc; E.utc += 86400 - (E.utc % 86400) + 3600; E.ms += 100000; run(12); save("Ta_night"); E.knock = true; run(.04f); E.knock = false; run(1.2f); save("Tb_knock"); run(4.5f); save("Tc_again");
    E.utc = day, rules_reset(), scr_pick(S_CLAUDE); run(2);
    told(1, 'P', "deskbar", T0 += 5000, E.ms, 1); run(4); E.slope = .15f; run(1); save("Rh_lean"); E.slope = .45f; run(1); save("Ri_hold"); E.slope = -.45f; run(1); save("Rj_hold");
    scr_pair("http://192.168.1.23/#482193", "482193"); run(1.5f); save("Epair"); scr_pair(NULL, NULL); run(1);
    return 0;
}
