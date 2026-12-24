// The bar's plain-C pieces on the Mac: text, parsing, the focus timer, touch, setup form.
//   tests/run.sh
#define _DARWIN_C_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cat.h"
#include "claude.h"
#include "critter.h"
#include "tilt.h"
#include "rules.h"
#include "feeds.h"
#include "focus.h"
#include "prefs.h"
#include "gfx.h"
#include "model.h"
#include "screens.h"
#include "tz.h"
#include "text.h"
#include "webform.h"
#include "spectrum.h"
#include "orient.h"
#include <math.h>

static int fails, checks;
#define CHECK(cond)                                                  \
    do {                                                             \
        checks++;                                                    \
        if (!(cond)) {                                               \
            fails++;                                                 \
            printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);   \
        }                                                            \
    } while (0)
#define CHECK_STR(a, b)                                                                  \
    do {                                                                                 \
        checks++;                                                                        \
        if (strcmp((a), (b))) {                                                          \
            fails++;                                                                     \
            printf("FAIL %s:%d  \"%s\" != \"%s\"\n", __FILE__, __LINE__, (a), (b));      \
        }                                                                                \
    } while (0)

static void clean(const char *in, const char *want) {
    char out[128];
    text_clean(in, out, sizeof(out));
    CHECK_STR(out, want);
}

static void test_text(void) {
    const char *same[] = {"Atl\u00e9tico Madrid", "Fenerbah\u00e7e", "Be\u015fikta\u015f", "\u0141\u00f3d\u017a", "\u0160koda \u017dilina", "\u0130stanbul", "Stra\u00dfe",
                          "8\u00b0", "Asha \u00b7 Golden", "\u201cQuote\u201d \u2014 it\u2019s\u2026"};
    for (size_t i = 0; i < sizeof(same) / sizeof(same[0]); i++) clean(same[i], same[i]);  // accents and quotes stay
    clean("LHR \u2192 DUB", "LHR - DUB");
    clean("A\u00a0B", "A B");
    clean("Party \U0001F389 time", "Party  time");               // emoji dropped
    clean("\u6771\u4eac Tokyo", " Tokyo");                       // letters the fonts don't have
    clean("tab\there\nline", "tab here line");
    clean(NULL, "");
    char small[6];
    text_clean("Atl\u00e9tico", small, sizeof(small));           // never cut through a letter
    CHECK_STR(small, "Atl\u00e9");
    text_clean("Atle\u00e9", small, sizeof(small));
    CHECK_STR(small, "Atle");
    char broken[16];
    text_clean("ab\xC3", broken, sizeof(broken));                // cut short at the end
    CHECK(!strncmp(broken, "ab", 2));
    text_clean("\xFF\xFE\x80 ok", broken, sizeof(broken));
    CHECK(strstr(broken, "ok") != NULL);
    // every letter that is kept can be drawn
    int missing = 0;
    for (unsigned c = 0xA1; c <= 0x21B; c++) {
        char u[3] = {(char)(0xC0 | c >> 6), (char)(0x80 | (c & 63)), 0}, o[8];
        text_clean(u, o, sizeof(o));
        if (strcmp(u, o)) continue;
        if (!g_has(F_MED, c) || !g_has(F_BOLD, c)) missing++, printf("no U+%04X ", c);
    }
    CHECK(missing == 0);
}

static void test_iso(void) {
    struct tm tm = {.tm_year = 2027 - 1900, .tm_mon = 0, .tm_mday = 2, .tm_hour = 20};
    CHECK(model_iso_to_epoch("2027-01-02T20:00:00Z") == (int64_t)timegm(&tm));
    CHECK(model_iso_to_epoch("2027-01-02T21:00:00+01:00") == (int64_t)timegm(&tm));
    CHECK(model_iso_to_epoch("2027-01-02T15:00:00-05:00") == (int64_t)timegm(&tm));
    struct tm d = {.tm_year = 2026 - 1900, .tm_mon = 11, .tm_mday = 24};
    CHECK(model_iso_to_epoch("2026-12-24") == (int64_t)timegm(&d));
    struct tm leap = {.tm_year = 2028 - 1900, .tm_mon = 1, .tm_mday = 29, .tm_hour = 12};
    CHECK(model_iso_to_epoch("2028-02-29T12:00:00Z") == (int64_t)timegm(&leap));
    CHECK(model_iso_to_epoch("garbage") == 0);
    CHECK(model_iso_to_epoch(NULL) == 0);
}

static void test_webform(void) {
    char v[160];
    const char *body = "xssid=no&ssid=My+Home%20Net&pass=p%40ss%26w%3D&link=http%3A%2F%2F10.0.0.2%3A8787%2F%3Ftoken%3Dabc&empty=";
    webform_value(body, "ssid", v, sizeof(v));
    CHECK_STR(v, "My Home Net");
    webform_value(body, "pass", v, sizeof(v));
    CHECK_STR(v, "p@ss&w=");
    webform_value(body, "link", v, sizeof(v));
    CHECK_STR(v, "http://10.0.0.2:8787/?token=abc");
    webform_value(body, "empty", v, sizeof(v));
    CHECK_STR(v, "");
    webform_value(body, "missing", v, sizeof(v));
    CHECK_STR(v, "");
    char tiny[4];
    webform_value(body, "ssid", tiny, sizeof(tiny));
    CHECK_STR(tiny, "My ");
    webform_value("a=%zz%4", "a", v, sizeof(v));  // bad escapes pass through
    CHECK_STR(v, "%zz%4");

    CHECK(webform_is_ical("https://calendar.google.com/calendar/ical/someone%40example.com/private-abc/basic.ics"));
    CHECK(!webform_is_ical("https://calendar.google.com/calendar/u/0?cid=c29tZW9uZQ"));  // the sharing link
    CHECK(!webform_is_ical("http://example.com/a.ics") && !webform_is_ical("") && !webform_is_ical("hello"));
    char e[64];
    webform_escape(e, sizeof(e), "<b>\"Cafe\" & 'Co'</b>");
    CHECK_STR(e, "&lt;b&gt;&quot;Cafe&quot; &amp; &#39;Co&#39;&lt;/b&gt;");
    char e2[10];
    webform_escape(e2, sizeof(e2), "<<<<<<<<");
    CHECK(strlen(e2) < sizeof(e2));
}

// run a signal through the visualiser for a few frames, return the bars
static void spectrum_feed(spectrum_t *sp, double hz, double amp, int frames, float bars[SPEC_BANDS], unsigned noise) {
    int16_t x[SPEC_N];
    static long t;
    for (int f = 0; f < frames; f++) {
        for (int i = 0; i < SPEC_N; i++, t++) {
            double v = amp * sin(2 * M_PI * hz * t / 16000.0);
            if (noise) v += amp * ((rand() % 2001) / 1000.0 - 1.0);
            x[i] = (int16_t)(v * 32767);
        }
        spectrum_run(sp, x, bars);
    }
}

static int loudest_band(const float *bars) {
    int best = 0;
    for (int i = 1; i < SPEC_BANDS; i++)
        if (bars[i] > bars[best]) best = i;
    return best;
}

static int band_of(double hz) {
    for (int i = 0; i < SPEC_BANDS; i++)
        if (hz >= spectrum_band_hz(i) && hz < spectrum_band_hz(i + 1)) return i;
    return -1;
}

static void test_spectrum(void) {
    static spectrum_t sp;
    float bars[SPEC_BANDS];
    CHECK(fabsf(spectrum_band_hz(0) - 80) < 0.01f);
    CHECK(fabsf(spectrum_band_hz(SPEC_BANDS) - 7000) < 1);

    // a tone lights its own band, whatever the pitch
    const double tones[] = {120, 440, 1000, 2500, 6000};
    for (int i = 0; i < 5; i++) {
        spectrum_init(&sp, 16000);
        spectrum_feed(&sp, tones[i], 0.3, 12, bars, 0);
        CHECK(loudest_band(bars) == band_of(tones[i]));
        CHECK(bars[loudest_band(bars)] > 0.8f);
    }
    // a full-scale tone reads about 0 dB in its band (amplitudes are relative to full scale)
    spectrum_init(&sp, 16000);
    sp.tilt = 0;
    spectrum_feed(&sp, 1000, 1.0, 2, bars, 0);
    CHECK(sp.last_db > -2 && sp.last_db < 0.5f);

    // silence, and a quiet hiss, stay low
    spectrum_init(&sp, 16000);
    spectrum_feed(&sp, 0, 0, 10, bars, 0);
    for (int i = 0; i < SPEC_BANDS; i++) CHECK(bars[i] < 0.01f);
    spectrum_init(&sp, 16000);
    spectrum_feed(&sp, 0, 0.0003, 10, bars, 1);  // about -70 dB a band: what the bar hears in a quiet room
    for (int i = 0; i < SPEC_BANDS; i++) CHECK(bars[i] < 0.05f);
    // a soft tone shows, but doesn't fill the neighbouring bars
    spectrum_init(&sp, 16000);
    spectrum_feed(&sp, 1000, 0.003, 12, bars, 0);  // about -50 dB
    CHECK(loudest_band(bars) == band_of(1000));
    CHECK(bars[band_of(1000)] > 0.6f);
    CHECK(bars[0] < 0.05f && bars[SPEC_BANDS - 1] < 0.05f);

    // loud flat noise fills every band (without the treble lift)
    spectrum_init(&sp, 16000);
    sp.tilt = 0;
    spectrum_feed(&sp, 0, 0.2, 30, bars, 1);
    int lit = 0;
    for (int i = 0; i < SPEC_BANDS; i++) lit += bars[i] > 0.3f;
    CHECK(lit == SPEC_BANDS);

    // sound that falls 6 dB an octave, like music heard across a room, comes out
    // level once the treble lift is on: no bar more than a third off the others
    spectrum_init(&sp, 16000);
    {
        int16_t x[SPEC_N];
        long t = 0;
        for (int f = 0; f < 20; f++) {
            for (int i = 0; i < SPEC_N; i++, t++) {
                double v = 0;
                for (int b = 0; b < SPEC_BANDS; b++) {
                    double hz = sqrt(spectrum_band_hz(b) * spectrum_band_hz(b + 1));
                    v += 0.05 * (100.0 / hz) * sin(2 * M_PI * hz * t / 16000.0 + b);
                }
                x[i] = (int16_t)(v * 32767);
            }
            spectrum_run(&sp, x, bars);
        }
        float lo = 1, hi = 0;
        for (int b = 0; b < SPEC_BANDS; b++) lo = bars[b] < lo ? bars[b] : lo, hi = bars[b] > hi ? bars[b] : hi;
        CHECK(hi - lo < 0.34f);
        CHECK(lo > 0.5f);
    }

    // after music stops the bars fall within a second (about 31 frames)
    spectrum_init(&sp, 16000);
    spectrum_feed(&sp, 440, 0.3, 10, bars, 0);
    spectrum_feed(&sp, 0, 0, 31, bars, 0);
    CHECK(bars[band_of(440)] < 0.05f);

    // a DC offset from the microphones doesn't light the lowest band
    spectrum_init(&sp, 16000);
    int16_t dc[SPEC_N];
    for (int i = 0; i < SPEC_N; i++) dc[i] = 3000;
    for (int f = 0; f < 5; f++) spectrum_run(&sp, dc, bars);
    CHECK(bars[0] < 0.01f);
}

// which way up, from real readings: on its side the bar read x 0.02 y 0.76 z 0.53
static void test_orient(void) {
    CHECK(orient_classify(0.02f, 0.76f, 0.53f, 1) == 1);   // on its side, tilted back (as on the desk)
    CHECK(orient_classify(0.02f, -0.76f, 0.53f, 1) == 3);  // on the other long edge
    CHECK(orient_classify(0.02f, 0.76f, 0.53f, 3) == 3);   // after BOOT+PWR swapped the sides
    CHECK(orient_classify(0.02f, -0.76f, 0.53f, 3) == 1);
    CHECK(orient_classify(0.0f, 1.0f, 0.0f, 1) == 1);      // straight up on its edge
    CHECK(orient_classify(0.95f, 0.05f, 0.2f, 1) == 0);    // standing up
    CHECK(orient_classify(-0.95f, 0.05f, 0.2f, 1) == 0);   // standing on its other end
    CHECK(orient_classify(0.0f, 0.0f, 1.0f, 1) == -1);     // flat on the desk: keep it as it is
    CHECK(orient_classify(0.1f, 0.3f, -0.98f, 1) == -1);   // face down (focus): keep it
    CHECK(orient_classify(0.6f, 0.6f, 0.3f, 1) == -1);     // held at an angle: can't tell
    CHECK(orient_classify(0.3f, 0.35f, 0.8f, 1) == -1);    // nearly flat
    CHECK(orient_classify(0.2f, 0.5f, 0.84f, 1) == 1);     // leaning well back but still on its edge
}

// odd answers from the services: nothing may crash, overflow or wipe good data
static void test_feeds_edge(void) {
    static model_t m;
    char tz[40], lg[24];
    double a, b;
    feed_team_t t;
    feed_place_t p;
    feed_route_t r;
    m.weather_ok = true, m.temp = 12;
    const char *odd[] = {"", "not json", "{}", "[]", "null", "{\"events\":7,\"results\":[],\"items\":[1],\"current\":{},\"ac\":{},\"standings\":[],\"children\":[{}]}", "{\"events\":[null,{\"competitions\":[]}],\"ac\":[null,5,{}]}"};
    for (size_t i = 0; i < sizeof(odd) / sizeof(odd[0]); i++) {
        CHECK(!feed_weather(odd[i], &m, tz, sizeof(tz)) && m.temp == 12);
        CHECK(!feed_team(odd[i], "x", &t));
        CHECK(!feed_place(odd[i], &p));
        CHECK(!feed_table(odd[i], "83", &m));
        CHECK(!feed_route(odd[i], &r));
        feed_fixtures(odd[i], false, &m, lg, sizeof(lg));
        feed_scoreboard(odd[i], "83", 1798020000, 0, &m);
        feed_planes(odd[i], &m, &a, &b);
        CHECK(!m.fb_match.valid && !m.fb_next.valid);
    }
    CHECK(feed_weather("{\"timezone\":\"A/Very/Long/Zone/Name/That/Does/Not/Fit/In/The/Space\",\"current\":{\"temperature_2m\":-2.6,\"weather_code\":71},"
                       "\"daily\":{\"time\":[\"2026-12-22\",\"2026-12-23\",\"bad\",\"2026-12-25\"],\"temperature_2m_max\":[3,11,1],\"temperature_2m_min\":[1,5],\"weather_code\":[0,61]}}", &m, tz, sizeof(tz)));
    CHECK(m.temp == -3 && !strcmp(m.weather_icon, "snow") && strlen(tz) == sizeof(tz) - 1);
    CHECK(m.n_wx_days == 2 && !strcmp(m.wx_days[0].day, "Wed") && m.wx_days[0].low == 5 && m.wx_days[0].rain == WX_NONE);
    CHECK(!strcmp(m.wx_days[1].day, "Fri") && m.wx_days[1].high == WX_NONE);
}

static void test_focus(void) {
    int64_t t = 1000;
    focus_minutes(15);
    CHECK(focus_get(t).left == 900 && focus_get(t).phase == FOCUS_IDLE);
    focus_toggle(t);
    CHECK(focus_get(t + 60000).left == 840);
    focus_minutes(50);                       // not while it runs
    CHECK(focus_get(t).minutes == 15);
    focus_toggle(t + 60000);                 // pause
    CHECK(focus_get(t + 9999999).left == 840 && focus_tick(t + 9999999, 1) == 0);
    t = 10000000;
    focus_toggle(t);
    CHECK(focus_tick(t + 839000, 1) == 0 && focus_tick(t + 840000, 1) == 1);
    CHECK(focus_get(t + 840000).phase == FOCUS_BREAK && focus_get(t + 840000).left == 300 && focus_get(t).done_today == 1);
    CHECK(focus_tick(t + 840000 + 300000, 1) == 2 && focus_get(t).phase == FOCUS_IDLE);
    focus_flip(true, t);                     // laid face down: starts; picked up: pauses; down again: carries on
    CHECK(focus_get(t + 1000).left == 899);
    focus_flip(false, t + 1000);
    CHECK(focus_get(t + 5000).paused && focus_get(t + 5000).left == 899);
    focus_flip(true, t + 5000);
    CHECK(!focus_get(t + 6000).paused && focus_get(t + 6000).left == 898);
    focus_stop();
    focus_toggle(t);                         // started by hand: turning it over changes nothing
    focus_flip(true, t), focus_flip(false, t + 1000);
    CHECK(!focus_get(t + 1000).paused);
    CHECK(focus_tick(t, 2) == 0 && focus_get(t).done_today == 0);  // a new day
    focus_stop();
}

// fingers on the screens
static int s_cmds[64], s_n_cmds;
static float s_val;
void app_music(music_cmd_t c, float v) { if (s_n_cmds < 64) s_cmds[s_n_cmds++] = c; s_val = v; }
static int s_todo;
void app_do(todo_t t) { s_todo = t; }
bool app_qr(const char *t, uint8_t *b, int max, int *size) { (void)t, (void)b, (void)max; *size = 0; return false; }
static env_t E = {.utc = 1798020000, .ms = 1, .wifi = W_OK, .ap_name = "", .ap_pass = "", .ssid = "", .problem = ""};
static void frames(int n) { while (n--) E.ms += 40, scr_touch(false, 0, 0), scr_frame(&E, .04f); }
static void tap_at(float x, float y) { scr_touch(true, x, y), scr_frame(&E, .04f), scr_touch(true, x + 2, y), scr_frame(&E, .04f), frames(1); }
static void swipe(float from, float to) { for (int i = 0; i <= 6; i++) scr_touch(true, from + (to - from) * i / 6, 80), scr_frame(&E, .04f); frames(30); }
static uint8_t *file(const char *p) { FILE *f = fopen(p, "rb"); if (!f) exit(2); fseek(f, 0, 2); long n = ftell(f); rewind(f); uint8_t *b = malloc(n); if (fread(b, 1, n, f) != (size_t)n) exit(2); fclose(f); return b; }
static void test_touch(void) {
    static model_t m;
    scr_init(1), scr_model(&m), frames(5);
    CHECK(scr_now() == S_HOME && !scr_busy());
    // all the way round in the order they asked for, over the corner, and back the other way
    static const screen_t ORDER[] = {S_HOME, S_CALENDAR, S_WEATHER, S_CLAUDE, S_FOCUS, S_FOOTBALL, S_PLANES, S_MUSIC};
    CHECK(sizeof(ORDER) / sizeof(ORDER[0]) == S_COUNT);
    for (int i = 1; i <= S_COUNT; i++) { swipe(500, 200); CHECK(scr_now() == ORDER[i % S_COUNT] && !scr_busy()); }
    for (int i = S_COUNT - 1; i >= 0; i--) { swipe(200, 500); CHECK(scr_now() == ORDER[i] && !scr_busy()); }
    swipe(300, 285);                         // a wobble isn't a swipe
    CHECK(scr_now() == S_HOME);
    tap_at(320, 60), frames(3);              // the cat comes to see
    CHECK(cat_act() == CAT_RUN || cat_act() == CAT_WALK || cat_act() == CAT_HUNT || cat_act() == CAT_LOVE);

    scr_go(S_FOCUS);
    tap_at(490, 138); CHECK(focus_get(E.ms).minutes == 15);
    tap_at(600, 138); CHECK(focus_get(E.ms).minutes == 50);
    tap_at(548, 138); CHECK(focus_get(E.ms).minutes == 25);
    tap_at(548, 64);  CHECK(focus_get(E.ms).phase == FOCUS_WORK);
    tap_at(548, 64);  CHECK(focus_get(E.ms).paused);
    tap_at(548, 138); CHECK(focus_get(E.ms).phase == FOCUS_IDLE);

    scr_go(S_MUSIC);
    tap_at(556, 68); CHECK(s_n_cmds == 0);   // nothing playing: nothing to press
    m.speaker = m.speaker_next = m.speaker_prev = m.speaker_seek = true, m.music_dur = 200, m.music_vol = .5f;
    strcpy(m.music_state, "PLAYING"), strcpy(m.music_title, "Song"), scr_model(&m), frames(2);
    tap_at(544, 60), tap_at(600, 60), tap_at(488, 60), tap_at(470, 128);
    CHECK(s_n_cmds == 4 && s_cmds[0] == M_TOGGLE && s_cmds[1] == M_NEXT && s_cmds[2] == M_PREV && s_cmds[3] == M_MUTE);
    tap_at(308, 136); CHECK(s_n_cmds == 5 && s_cmds[4] == M_SEEK && s_val > 95 && s_val < 105);
    tap_at(308, 60); CHECK(s_n_cmds == 5);   // the title isn't a button
    // the volume: a tap is one small step, a drag follows the finger, never a jump to full
    s_n_cmds = 0, tap_at(610, 128);
    CHECK(s_n_cmds >= 1 && s_cmds[s_n_cmds - 1] == M_VOLUME && fabsf(s_val - .55f) < .001f);
    frames(60);                              // the speaker's own answer counts again
    s_n_cmds = 0, tap_at(500, 128); CHECK(fabsf(s_val - .45f) < .001f);
    frames(60), s_n_cmds = 0;
    for (int k = 0; k <= 20; k++) scr_touch(true, 560 - k * 2, 128), scr_frame(&E, .04f), E.ms += 40;
    frames(3);
    CHECK(s_cmds[s_n_cmds - 1] == M_VOLUME && fabsf(s_val - (.5f - 40 / 126.0f)) < .01f && s_n_cmds < 9);
    CHECK(scr_now() == S_MUSIC && !scr_busy());
    for (int k = 0; k <= 20; k++) scr_touch(true, 560 + k * 30, 128), scr_frame(&E, .04f), E.ms += 40;
    frames(3); CHECK(s_val == 1);            // stops at the ends
    swipe(520, 200); CHECK(scr_now() == S_HOME);   // swiping still works above the slider
    scr_go(S_MUSIC), frames(5), s_n_cmds = 0;
    scr_banner("goal", "GOAL!", "1 - 0"), frames(5);
    tap_at(544, 60), frames(20);             // the first tap only puts the pop-up away
    CHECK(s_n_cmds == 0);
    tap_at(544, 60); CHECK(s_n_cmds == 1);

    // the menu: hold a finger still for a second
    m.speaker = false, scr_model(&m), scr_go(S_HOME), frames(5), s_todo = 0;
#define HOLD(x, y) do { for (int k = 0; k < 30; k++) scr_touch(true, x + k % 3, y), scr_frame(&E, .04f), E.ms += 40; } while (0)
    HOLD(100, 100); frames(12);              // letting go doesn't press anything
    CHECK(s_todo == DO_NOTHING && scr_now() == S_HOME);
    tap_at(400, 100); CHECK(s_todo == DO_TURN); s_todo = 0, frames(3);
    tap_at(400, 100); CHECK(s_todo == DO_TURN); s_todo = 0;   // still open: turn it back
    tap_at(540, 100), frames(12); CHECK(s_todo == DO_NOTHING);  // Close
    tap_at(100, 100), frames(5); CHECK(s_todo == DO_NOTHING);   // closed: just the cat
    HOLD(300, 80); frames(3), tap_at(240, 100); CHECK(s_todo == DO_SETUP); s_todo = 0, frames(12);
    HOLD(300, 80); frames(3), tap_at(100, 100); CHECK(s_todo == DO_PAIR); s_todo = 0, frames(12);
    // the code for the control centre: a tap takes it away and does nothing else, and it runs out
    scr_pair("http://192.168.1.23/#482193", "482193"), frames(10); CHECK(scr_pairing());
    swipe(500, 200), frames(3); CHECK(!scr_pairing() && scr_now() == S_HOME);
    scr_pair("http://192.168.1.23/#482193", "482193"), frames(2900); CHECK(scr_pairing());
    frames(120); CHECK(!scr_pairing() && scr_now() == S_HOME);
    scr_sleep(true), frames(90); CHECK(scr_asleep());                         // it wakes up to show the code, and one tap is enough
    scr_pair("http://192.168.1.23/#482193", "482193"), frames(10); CHECK(scr_pairing() && !scr_asleep() && scr_now() == S_HOME);
    tap_at(400, 60), frames(3); CHECK(!scr_pairing() && !scr_asleep());
    HOLD(300, 80); frames(400), tap_at(100, 100); CHECK(s_todo == DO_NOTHING);  // closes itself
    swipe(500, 200); CHECK(scr_now() == S_CALENDAR && s_todo == DO_NOTHING);
    m.speaker = true, scr_model(&m), scr_go(S_MUSIC), frames(5);
    HOLD(560, 128); frames(5), tap_at(100, 100); CHECK(s_todo == DO_NOTHING);   // resting on the volume isn't the menu
    // leaving setup without changing anything
    E.wifi = W_SETUP, E.ssid = "Home", frames(3), tap_at(584, 24); CHECK(s_todo == DO_BACK); s_todo = 0;
    E.ssid = "", frames(3), tap_at(584, 24); CHECK(s_todo == DO_NOTHING);       // first start: nowhere to go back to
    E.wifi = W_OK, scr_go(S_HOME), frames(5);

    // every screen, with nothing at all to show and with every text far too long
    for (int full = 0; full < 2; full++) {
        if (full) {
            memset(&m, 0, sizeof(m));
#define LONG(f) (memset(f, 'W', sizeof(f) - 1), f[sizeof(f) - 1] = 0)
            LONG(m.weather_label), LONG(m.music_title), LONG(m.music_artist), LONG(m.music_where), LONG(m.fb_next.home_name), LONG(m.fb_next.away_name), LONG(m.fb_next.league);
            LONG(m.fb_next.home), LONG(m.fb_next.away), LONG(m.pl_near.from), LONG(m.pl_near.to), LONG(m.pl_near.from_city), LONG(m.pl_near.to_city), LONG(m.pl_near.airline), LONG(m.pl_near.callsign);
            strcpy(m.fb_next.state, "pre"), strcpy(m.music_state, "PLAYING");
            m.weather_ok = m.speaker = m.fb_ok = m.fb_next.valid = m.pl_ok = m.pl_near.valid = m.cal_configured = true;
            m.fb_next.start = E.utc + 9e6, m.pl_n = 8, m.fb_table_n = 5, m.n_events = 6, m.n_holidays = 3, m.n_wx_days = 3, m.temp = m.high = m.low = -88, m.pl_near.alt = 45000, m.pl_near.speed = 600;
            for (int i = 0; i < 6; i++) LONG(m.events[i].title), LONG(m.events[i].location), m.events[i].start = E.utc + i * 90000, m.events[i].end = m.events[i].start + 60;
            for (int i = 0; i < 5; i++) LONG(m.fb_table[i].name), m.fb_table[i].points = 114, m.fb_table[i].gd = -104, m.fb_table[i].played = 38, m.fb_table[i].rank = 20;
            for (int i = 0; i < 8; i++) LONG(m.pl_list[i].callsign), m.pl_list[i].dist = 99;
            for (int i = 0; i < 3; i++) LONG(m.holidays[i].title), LONG(m.wx_days[i].day), m.wx_days[i].high = m.wx_days[i].low = -88, m.wx_days[i].rain = 100;
        } else memset(&m, 0, sizeof(m));
        scr_model(&m);
        for (int i = 0; i < S_COUNT; i++) {
            scr_go(i), frames(6);
            CHECK(g_px[0] < 0x1000000);
        }
        for (E.wifi = W_OK; E.wifi <= W_LOST; E.wifi++) frames(3);
        E.wifi = W_OK, E.utc = full ? E.utc : 0, frames(3), E.utc = 1798020000;
    }
}

// -- which page shows when -------------------------------------------------------------
static rules_in_t R;
static int s_page;
static bool s_woke;
static void pass(int sec) {              // that many seconds go by, 5 looks each
    for (int i = 0; i < sec * 5; i++) {
        R.ms += 200;
        rules_out_t o = rules_step(&R, s_page);
        s_woke |= o.wake;
        if (o.go >= 0) s_page = o.go;
    }
}
enum { SONG = 10 };                      // seconds a new song shows while Claude works
static void pick(int page) { rules_hand(page), s_page = page, R.touched = R.ms; }
static void begin(int hour) { rules_reset(), R = (rules_in_t){.ms = 5000, .hour = hour}, s_page = S_HOME, s_woke = false; }
static void test_rules(void) {
    // songs
    begin(12), pass(5); CHECK(s_page == S_HOME);
    R.playing = true, R.song = 1, pass(1); CHECK(s_page == S_MUSIC && !s_woke);
    pick(S_WEATHER), pass(3000); CHECK(s_page == S_WEATHER);      // stays, however long the song
    R.song = 2, pass(1); CHECK(s_page == S_MUSIC);                // the next song
    pick(S_HOME), R.song = 3, pass(600); CHECK(s_page == S_HOME);  // Home by hand: songs don't move it
    R.playing = false, pass(100), R.playing = true, R.song = 4, pass(10); CHECK(s_page == S_HOME);
    pick(S_PLANES), pass(5); CHECK(s_page == S_PLANES);
    R.playing = false, pass(10), R.playing = true, pass(5); CHECK(s_page == S_PLANES);   // only paused for a moment
    R.playing = false, pass(60); CHECK(s_page == S_PLANES);
    R.playing = true, pass(1); CHECK(s_page == S_MUSIC);          // started again
    R.playing = false, pass(1190); CHECK(s_page == S_MUSIC);      // stays when it ends,
    pass(15); CHECK(s_page == S_HOME);                            // and is Home after 20 minutes of nothing
    R.playing = true, pass(1); CHECK(s_page == S_MUSIC);          // from there songs move it again
    pick(S_WEATHER), R.finger = true, R.playing = true, R.song = 9, pass(5); CHECK(s_page == S_WEATHER);
    R.finger = false, pass(1); CHECK(s_page == S_MUSIC);          // not under your finger, but right after
    // an event: ten seconds, then Home
    begin(12), pick(S_PLANES), R.event = 777, pass(1); CHECK(s_page == S_CALENDAR && s_woke);
    pass(8); CHECK(s_page == S_CALENDAR);
    pass(3); CHECK(s_page == S_HOME);
    pass(500); CHECK(s_page == S_HOME);                           // once
    R.playing = true, R.song = 5, pass(1); CHECK(s_page == S_MUSIC);   // Home by itself: songs do move it
    pick(S_HOME), R.event = 888, pass(1); CHECK(s_page == S_CALENDAR);
    R.song = 6, pass(5); CHECK(s_page == S_CALENDAR);
    pass(30); CHECK(s_page == S_HOME);                            // still Home by hand
    pick(S_WEATHER), R.event = 999, pass(1), R.song = 7, pass(3); CHECK(s_page == S_CALENDAR);
    pass(8); CHECK(s_page == S_MUSIC);                            // the song that began meanwhile
    R.event = 1000, pass(2), pick(S_FOCUS), pass(30); CHECK(s_page == S_FOCUS);   // you swiped away: no going back
    // a setting changed during a short look doesn't end it, unless it hid the page
    begin(12), pick(S_FOCUS), R.timer = true, R.event = 1100, pass(2); CHECK(s_page == S_CALENDAR);
    rules_prefs(), pass(10); CHECK(s_page == S_FOCUS);
    R.event = 1200, pass(2), prefs_set("pages", "home,calendar,music"), rules_prefs(), pass(10); CHECK(s_page == S_HOME);
    prefs_reset(), R.timer = false;
    prefs_set("focus_a", "10"), prefs_set("focus_b", "20"), prefs_set("focus_c", "40"), focus_stop(), focus_prefs();
    CHECK(focus_get(0).minutes == 20);
    focus_minutes(40), focus_prefs(); CHECK(focus_get(0).minutes == 40);
    prefs_reset(), focus_minutes(25);
    // a match
    begin(20), pick(S_HOME), R.match_on = true, R.kickoff = 50, pass(1); CHECK(s_page == S_FOOTBALL && s_woke);
    pick(S_WEATHER), pass(3000); CHECK(s_page == S_WEATHER);      // once
    pick(S_FOOTBALL), R.event = 5, pass(2); CHECK(s_page == S_CALENDAR);
    pass(11); CHECK(s_page == S_FOOTBALL);                        // back to the match
    R.match_on = false, R.kickoff = 0, pass(100); CHECK(s_page == S_FOOTBALL);
    // Claude
#define USE() (R.claude = R.claude_asked = R.ms, R.claude_here = true)
    begin(12), USE(), R.claude_busy = true, pass(1), R.playing = true, R.song = 71, pass(1); CHECK(s_page == S_MUSIC);
    USE(), pass(1), pick(S_PLANES), pass(5); CHECK(s_page == S_PLANES);   // you swiped after sending it: that counts
    USE(), pass(1); CHECK(s_page == S_CLAUDE);                            // the next message does its thing
    begin(12), pick(S_PLANES), USE(), pass(1); CHECK(s_page == S_CLAUDE && s_woke);
    pick(S_WEATHER), R.claude_busy = true, pass(900); CHECK(s_page == S_WEATHER);   // stays while it works
    for (int p = 0; p < S_COUNT; p++) {  // but every message you send brings Claude up, whatever page you had picked
        pick(p), pass(3), R.claude_asked = R.ms, pass(1); CHECK(s_page == S_CLAUDE);
        pick(p), pass(600); CHECK(s_page == p);                   // once: swipe away and it stays
    }
    R.event = 60, pass(2), R.claude_asked = R.ms, pass(7); CHECK(s_page == S_CALENDAR);   // asked during a short look: afterwards
    pass(3); CHECK(s_page == S_CLAUDE);
    pick(S_PLANES), R.event = 61, R.claude_asked = R.ms, pass(5); CHECK(s_page == S_CALENDAR);   // at the same moment
    pass(7); CHECK(s_page == S_CLAUDE);
    pick(S_WEATHER), R.finger = true, R.claude_asked = R.ms, pass(5); CHECK(s_page == S_WEATHER);
    R.finger = false, pass(1); CHECK(s_page == S_CLAUDE);
    pick(S_WEATHER);
    R.playing = true, R.song = 1, pass(SONG); CHECK(s_page == S_MUSIC);        // a song while it works: ten seconds,
    pass(1); CHECK(s_page == S_CLAUDE); pass(60); CHECK(s_page == S_CLAUDE); // then Claude, though Weather was picked
    R.song = 11, pass(1), R.song = 12, pass(SONG); CHECK(s_page == S_MUSIC);   // title first, then the artist: one song
    pass(1); CHECK(s_page == S_CLAUDE);
    R.song = 13, pass(3), R.song = 14, pass(SONG); CHECK(s_page == S_MUSIC);   // skipping: ten seconds for the last one
    pass(1); CHECK(s_page == S_CLAUDE);
    for (int p = 0; p < S_COUNT; p++) {  // the page you pick stays until the next song, Home and Music too
        pick(p), pass(600); CHECK(s_page == p);
        R.song++, pass(SONG); CHECK(s_page == S_MUSIC);
        pass(1); CHECK(s_page == S_CLAUDE);
    }
    pick(S_HOME), R.claude_busy = false, R.song++, pass(600); CHECK(s_page == S_HOME);   // Claude rests: Home by hand stays
    R.claude_busy = true, pass(600); CHECK(s_page == S_HOME);
    R.song++, pass(SONG); CHECK(s_page == S_MUSIC); pass(1); CHECK(s_page == S_CLAUDE);
    R.song++, pass(2), pick(S_PLANES), pass(600); CHECK(s_page == S_PLANES);       // you swiped away: no going back
    R.song++, pass(2), R.finger = true, pass(20); CHECK(s_page == S_MUSIC);        // not under your finger
    R.finger = false, pass(1); CHECK(s_page == S_CLAUDE);
    R.song++, pass(2), R.claude_busy = false, pass(SONG); CHECK(s_page == S_CLAUDE);  // it finished meanwhile: that's what you see
    R.claude_busy = true, R.song++, pass(2), R.event = 70, pass(9); CHECK(s_page == S_CALENDAR);   // an event in those ten seconds
    pass(2); CHECK(s_page == S_CLAUDE);
    pick(S_FOOTBALL), R.match_on = true, R.song++, pass(SONG); CHECK(s_page == S_MUSIC);
    pass(1); CHECK(s_page == S_CLAUDE);                           // during your match too
    R.claude_busy = false, pick(S_FOOTBALL), R.song++, pass(9); CHECK(s_page == S_MUSIC);
    R.event = 71, pass(9); CHECK(s_page == S_CALENDAR);
    pass(2); CHECK(s_page == S_FOOTBALL);                         // without Claude: ten seconds each, back to the match
    R.match_on = false, R.song++, pass(60); CHECK(s_page == S_MUSIC);
    R.claude_busy = true, pass(1); CHECK(s_page == S_CLAUDE);     // Claude begins later: the song had its time
    R.claude_busy = false, R.song++, pass(2), R.claude_busy = true, pass(SONG - 2); CHECK(s_page == S_MUSIC);
    pass(1); CHECK(s_page == S_CLAUDE);                           // or gets the rest of its ten seconds
    R.claude_busy = false, R.song++, pass(20), R.song++, pass(2), R.claude_busy = true, pass(SONG - 2); CHECK(s_page == S_MUSIC);
    pass(1); CHECK(s_page == S_CLAUDE);                           // counted from the newest song
    R.claude_busy = false, pick(S_MUSIC), pass(9), R.claude_busy = true, pass(600); CHECK(s_page == S_MUSIC);   // picked by you: stays
    R.song++, pass(SONG); CHECK(s_page == S_MUSIC); pass(1); CHECK(s_page == S_CLAUDE);
    R.claude_busy = false, R.song = 2, pass(1); CHECK(s_page == S_MUSIC);
    pass(60); CHECK(s_page == S_MUSIC);
    USE(), pass(1); CHECK(s_page == S_CLAUDE);                    // next time
    begin(12), pick(S_HOME), USE(), pass(1); CHECK(s_page == S_CLAUDE);
    begin(12), pick(S_FOCUS), R.timer = R.claude_busy = true, USE(), R.playing = true, R.song = 3, pass(60); CHECK(s_page == S_FOCUS);  // you're concentrating
    R.claude_asked = R.ms, pass(60); CHECK(s_page == S_FOCUS);
    R.timer = false, pass(5); CHECK(s_page == S_FOCUS);           // and it doesn't jump when the timer ends
    // nothing going on for 20 minutes: Home, but never from a page you picked
    for (int p = 0; p < S_COUNT; p++) { begin(12), pick(p), pass(9000); CHECK(s_page == p); }
    begin(12), pick(S_WEATHER), USE(), R.claude_busy = true, pass(3000); CHECK(s_page == S_CLAUDE);   // it works for long
    R.claude_busy = false, pass(1190); CHECK(s_page == S_CLAUDE);
    pass(15); CHECK(s_page == S_HOME && !rules_asleep());
    R.claude_asked = R.ms, pass(600), R.touched = R.ms, pass(1190); CHECK(s_page == S_CLAUDE);        // a touch counts
    pass(15); CHECK(s_page == S_HOME);
    R.claude_asked = R.ms, pass(5), pick(S_CLAUDE), pass(9000); CHECK(s_page == S_CLAUDE);            // picked
    begin(12), R.match_on = true, R.kickoff = 50, pass(7000); CHECK(s_page == S_FOOTBALL);
    R.match_on = false, pass(1190); CHECK(s_page == S_FOOTBALL); pass(15); CHECK(s_page == S_HOME);
    // night
    begin(22), pick(S_WEATHER), pass(3000); CHECK(!rules_asleep());
    R.hour = 23, pass(2); CHECK(rules_asleep());
    R.playing = true, R.song = 1, pass(5); CHECK(rules_asleep());  // songs don't wake it
    rules_wake(), s_page = S_HOME, R.touched = R.ms, pass(30); CHECK(!rules_asleep());
    pass(100); CHECK(!rules_asleep());                            // while it plays
    R.playing = false, pass(2); CHECK(rules_asleep() && s_page != S_CALENDAR);
    R.event = 3, pass(1); CHECK(!rules_asleep() && s_page == S_CALENDAR);
    pass(11); CHECK(!rules_asleep() && s_page == S_HOME);
    pass(61); CHECK(rules_asleep());
    R.hour = 3, pass(1000); CHECK(rules_asleep());
    R.hour = 7, s_page = S_WEATHER, pass(1); CHECK(!rules_asleep() && s_page == S_HOME);
    pass(1000); CHECK(!rules_asleep());
    for (int k = 0; k < 4; k++) {        // late nights
        begin(23), R.match_on = k == 0, R.playing = k == 1, R.timer = k == 2, R.claude_here = k == 3;
        pass(4000); CHECK(!rules_asleep());
        R.match_on = R.playing = R.timer = R.claude_here = false, pass(62); CHECK(rules_asleep());
    }
    // Claude at night: it may work on alone, and wakes the bar only when you ask it something
    begin(23), USE(), R.claude_busy = true, pass(5); CHECK(s_page == S_CLAUDE && !rules_asleep());
    R.claude_here = false, pass(62); CHECK(rules_asleep());
    s_page = S_HOME, pass(5000); CHECK(rules_asleep());
    R.claude = R.ms, pass(5); CHECK(rules_asleep());              // opened by itself
    R.claude_here = true, pass(300); CHECK(rules_asleep());       // it finished something you asked for before
    s_woke = false, R.claude_asked = R.ms, pass(1); CHECK(!rules_asleep() && s_page == S_CLAUDE && s_woke);
    R.claude_here = false, pass(62); CHECK(rules_asleep()); s_page = S_HOME;
    R.claude = R.ms, pass(5), R.hour = 7, pass(30); CHECK(!rules_asleep() && s_page == S_HOME);  // the morning is Home, not Claude
    begin(-1), pass(1000); CHECK(!rules_asleep());                // it doesn't know the time yet
    rules_reset();
}

// -- the Claude light --------------------------------------------------------------------
static bool told(uint32_t id, char kind, const char *project, int64_t t, int64_t now, int day) {
    claude_msg_t m = {.session = id, .kind = kind, .t = t, .five = {-1, 0}, .week = {-1, 0}};
    snprintf(m.project, sizeof(m.project), "%s", project);
    return claude_event(&m, now, day);
}
static void test_claude(const char *dir) {
    int64_t now = 1000000, t = 1700000000000;
    claude_view_t v;
#define SAY(id, k, ms) (now += (ms), t += (ms), told(id, k, "site", t, now, 1))
#define LOOK() (v = claude_look(now, 1, t / 1000), v.state)
    claude_reset();
    CHECK(LOOK() == C_IDLE && !v.came && !v.asked && !v.here && !claude_busy(&v));
    SAY(0x100, 'S', 0); CHECK(LOOK() == C_HELLO && v.came == now && !v.here && !strcmp(v.project, "site"));
    int64_t first = now;
    CHECK(!v.asked); SAY(0x100, 'P', 1000); CHECK(LOOK() == C_WORK && claude_busy(&v) && v.came == first && v.here && !v.kind && v.asked == now);
    int64_t asked = now;
    SAY(0x100, 'b', 5000); CHECK(LOOK() == C_WORK && v.kind == 'b' && v.secs == 5);
    SAY(0x100, 'T', 5000); CHECK(LOOK() == C_WORK && !v.kind && v.secs == 10 && v.asked == asked);
    SAY(0x100, 'w', 5000); CHECK(SAY(0x100, 'A', 20)); CHECK(LOOK() == C_ASK && claude_busy(&v));
    CHECK(!SAY(0x100, 'A', 6000)); CHECK(LOOK() == C_ASK);        // reminded: not news
    SAY(0x100, 'T', 4000); CHECK(LOOK() == C_WORK && v.secs == 25);
    SAY(0x100, 'D', 5000); CHECK(LOOK() == C_DONE && v.secs == 30 && v.done_today == 1 && !claude_busy(&v) && v.here);
    now += 11 * 60000; CHECK(LOOK() == C_IDLE && !v.here);
    SAY(0x100, 'P', 0); CHECK(LOOK() == C_WORK && v.came == first && v.here);   // still the same sitting
    SAY(0x100, 'D', 1000), SAY(0x100, 'P', 31 * 60000); CHECK(LOOK() == C_WORK && v.came == now);  // back after a break
    first = now;
    for (int i = 0; i < 17; i++) SAY(0x100, 'b', 10 * 60000 - 1);  // almost three hours on its own
    CHECK(LOOK() == C_WORK && v.came == first && !v.here);         // it works, but you're not there
    SAY(0x100, 'P', 5000); CHECK(LOOK() == C_WORK && v.came == first && v.here);
    for (int i = 0; i < 19; i++) SAY(0x100, 'b', 10 * 60000 - 1);
    SAY(0x100, 'P', 5000); CHECK(LOOK() == C_WORK && v.came == now);   // after a night of work: good morning
    claude_reset(), SAY(0x100, 'b', 10); CHECK(LOOK() == C_WORK && v.came == now && !v.here);  // the bar was just switched on
    first = now, SAY(0x100, 'P', 5000); CHECK(LOOK() == C_WORK && v.came == first && v.here);
    // messages that swap places or come twice
    claude_reset();
    CHECK(told(0x100, 'A', "x", t + 30, now, 1)); told(0x100, 'w', "x", t, now, 1); CHECK(LOOK() == C_ASK);
    told(0x100, 'w', "x", t + 60, now, 1); CHECK(LOOK() == C_ASK);
    told(0x100, 'T', "x", t + 9000, now, 1); CHECK(LOOK() == C_WORK);
    told(0x100, 'D', "x", t + 9500, now, 1), told(0x100, 'D', "x", t + 9500, now, 1), told(0x100, 'T', "x", t + 9400, now, 1);
    CHECK(LOOK() == C_DONE && v.done_today == 1);
    told(0x100, 'b', "x", t + 10000, now, 1), told(0x100, 'S', "x", t + 10010, now, 1); CHECK(LOOK() == C_WORK);
    told(0x100, 'I', "x", t + 10020, now, 1), told(0x100, 'T', "x", t + 10050, now, 1); CHECK(LOOK() == C_IDLE);
    // several at once
    t += 20000, claude_reset();
    SAY(0x100, 'P', 0), SAY(0x200, 'P', 1000), SAY(0x300, 'P', 1000); CHECK(LOOK() == C_WORK && v.more == 2);
    SAY(0x100, 'A', 1000); CHECK(LOOK() == C_ASK && v.more == 2);
    SAY(0x100, 'E', 10), SAY(0x200, 'D', 10); CHECK(LOOK() == C_WORK && v.more == 0);
    SAY(0x300, 'O', 10); CHECK(LOOK() == C_OOPS && v.more == 0);
    SAY(0x300, 'P', 10), SAY(0x300, 'F', 10); CHECK(LOOK() == C_LIMIT && !claude_busy(&v));
    // helpers belong to their session
    claude_reset(), SAY(0x100, 'P', 0), SAY(0x100, 'a', 1000), SAY(0x101, 'r', 1000), SAY(0x102, 'r', 10);
    CHECK(LOOK() == C_WORK && v.more == 0 && v.kind == 'a' && v.secs == 2);
    SAY(0x100, 'D', 1000); CHECK(LOOK() == C_WORK && v.kind == 'a' && v.more == 0);   // it goes on in the background
    CHECK(SAY(0x102, 'A', 1000)); CHECK(LOOK() == C_ASK && v.more == 0);
    SAY(0x102, 'E', 10), SAY(0x101, 'E', 10); CHECK(LOOK() == C_DONE);
    SAY(0x100, 'P', 10), SAY(0x103, 'r', 10), SAY(0x100, 'I', 10); CHECK(LOOK() == C_IDLE);
    // closing it, long after
    claude_reset(), SAY(0x100, 'P', 0), SAY(0x100, 'D', 1000); (void)LOOK(), first = v.came, now += 3600000;
    SAY(0x100, 'E', 0); CHECK(LOOK() == C_IDLE && v.came == first && !v.here);
    SAY(0x900, 'E', 0), SAY(0x900, 'q', 0); CHECK(LOOK() == C_IDLE && v.came == first);
    // a laptop shut in the middle of it; many sessions; another day
    SAY(0x100, 'b', 0), now += 16 * 60000; CHECK(LOOK() == C_IDLE);
    for (int i = 0; i < 40; i++) SAY(0x1000 + i * 256, 'P', 10);
    CHECK(LOOK() == C_WORK && v.more == 11);
    CHECK(claude_look(now, 2, t / 1000).done_today == 0);
    // what's left of the limits
    claude_reset(), (void)LOOK(); CHECK(v.five.left == -1 && v.week.left == -1);
    int64_t utc = t / 1000;
    claude_msg_t m = {.session = 0, .kind = 'L', .t = t, .five = {44, utc + 3600}, .week = {92, utc + 90000}};
    CHECK(!claude_event(&m, now, 1)); (void)LOOK();
    CHECK(v.five.left == 44 && v.five.reset == utc + 3600 && v.week.left == 92 && v.state == C_IDLE && !v.came);  // no sign of life
    m.t = t - 10, m.five.left = 50, claude_event(&m, now, 1), (void)LOOK(); CHECK(v.five.left == 44);   // overtaken
    SAY(0x100, 'P', 10), (void)LOOK(); CHECK(v.five.left == -1 && v.week.left == -1);   // used after the reset: it doesn't know
    m = (claude_msg_t){.session = 0x100, .kind = 'D', .t = t += 10, .five = {0, utc + 3600}, .week = {-1, 0}}, claude_event(&m, now, 1), (void)LOOK();
    CHECK(v.five.left == 0 && v.week.left == -1 && v.state == C_DONE);
    v = claude_look(now, 1, utc + 3600); CHECK(v.five.left == 100 && !v.five.reset);  // full again
    v = claude_look(now + 13 * 3600000LL, 1, utc); CHECK(v.five.left == -1);         // too old to be true
    claude_reset();

    // the messages themselves, made by the laptop's own script (tests/make_msg.py)
    char p[256];
    snprintf(p, sizeof(p), "%s/claude.msg", dir);
    FILE *f = fopen(p, "rb");
    uint8_t raw[CLAUDE_MAX + 40], key[CLAUDE_KEY], ack[8], len, want[8];
    int n = 0;
    CHECK(f != NULL);
    if (!f) return;
    for (int i = 0; i < CLAUDE_KEY; i++) key[i] = (uint8_t)i;
    while (fread(&len, 1, 1, f) == 1) {
        CHECK(fread(raw, 1, len, f) == len && fread(want, 1, 8, f) == 8);
        CHECK(claude_open(key, raw, len, &m, ack));
        CHECK(!memcmp(ack, want, 8) && m.session == 0xabcdef00u + n && m.kind == 'w' && m.t == 1766500000123);
        CHECK(n == 1 ? m.five.left == 44 && m.five.reset == 1766463000 && m.week.left == 100 && m.week.reset == 0 : m.five.left == -1 && m.week.left == (n == 2 ? 7 : -1));
        CHECK(n == 0 ? !strcmp(m.project, "deskbar") : n == 1 ? !strcmp(m.project, "Caf\u00e9 fermé 2") : n == 2 ? !m.project[0] : strlen(m.project) == 27);
        for (int i = 0; i < len; i++) {  // one changed bit anywhere: refused
            raw[i] ^= 4;
            CHECK(!claude_open(key, raw, len, &m, ack));
            raw[i] ^= 4;
        }
        for (int i = 0; i < len; i++) CHECK(!claude_open(key, raw, i, &m, ack));
        key[3] ^= 1; CHECK(!claude_open(key, raw, len, &m, ack)); key[3] ^= 1;
        n++;
    }
    CHECK(n == 4);
    fclose(f);
    CHECK(claude_hex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f", key) && key[31] == 31);
    CHECK(!claude_hex("00", key) && !claude_hex("", key) && !claude_hex("zz0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f", key));
}

// -- Claude's light on the other pages: two faint rows at the very bottom, nothing else ---------
static int red(int y) { return (int)(g_px[y * GW + 5] >> 16 & 255); }
static void test_line(void) {
    scr_go(S_WEATHER), E.claude = (claude_view_t){0}, frames(3);
    int calm = red(GH - 1), above = red(GH - 3), top = 0;
    CHECK(red(GH - 2) - calm < 3);
    for (claude_state_t st = C_WORK; st <= C_LIMIT; st++) {
        E.claude.state = st, top = 0;
        for (int i = 0; i < 100; i++) { frames(1), top = red(GH - 1) > top ? red(GH - 1) : top; CHECK(red(GH - 3) == above); }
        if (st != C_DONE) CHECK(top > calm + 15 && top < calm + 100);   // there, but quiet
    }
    scr_go(S_CLAUDE), frames(3), E.claude = (claude_view_t){0}, scr_go(S_HOME), frames(3);
}

// -- the rules on the real screens: sliding by itself, sleeping, waking -------------------------
static void look(int n) { while (n--) E.ms += 40, E.claude = claude_look(E.ms, 1, E.utc), scr_touch(false, 0, 0), scr_rules(&E), scr_frame(&E, .04f); }
static void test_pages(void) {
    static model_t m;
    memset(&m, 0, sizeof(m)), rules_reset(), claude_reset(), focus_stop();
    int64_t day = E.utc;                 // ten in the morning; no summer time in the model
    E.utc = day - day % 86400 + 10 * 3600;
    m.speaker = true, strcpy(m.music_state, "PLAYING"), strcpy(m.music_title, "One"), scr_model(&m), scr_go(S_HOME), look(2);
    CHECK(scr_now() == S_MUSIC && scr_busy());                    // slides there
    look(40); CHECK(!scr_busy());
    strcpy(m.music_title, "Two"), scr_model(&m); swipe(200, 500); look(5); CHECK(scr_now() == S_MUSIC);
    swipe(200, 500); look(200); CHECK(scr_now() == S_PLANES);     // swiped: stays
    scr_event(E.utc + 600), look(1); CHECK(scr_now() == S_CALENDAR);
    look(255); CHECK(scr_now() == S_HOME);
    told(0x100, 'P', "site", 5, E.ms, 1), look(1); CHECK(scr_now() == S_CLAUDE);
    look(60); CHECK(critter_there() && critter_act() == CR_TYPE && !scr_asleep());
    swipe(500, 200); look(500); CHECK(scr_now() == S_FOCUS);      // while Claude works: the page you pick stays,
    strcpy(m.music_title, "Three"), scr_model(&m), look(245); CHECK(scr_now() == S_MUSIC && !scr_busy());   // a song shows
    look(8); CHECK(scr_now() == S_CLAUDE && scr_busy());          // for ten seconds, then Claude slides in
    look(60); CHECK(!scr_busy() && critter_act() == CR_TYPE);
    told(0x100, 'D', "site", 9000, E.ms, 1), look(400); CHECK(critter_act() == CR_WAVE);
    claude_reset(), m.speaker = false, scr_model(&m), look(5); CHECK(!critter_there());
    for (int i = 0; i < 20000; i++) {    // it stays on its screen, whatever it does
        look(1);
        if (i % 97 == 0) critter_touch(i * 31 % 640);
        if (critter_x() < 30 || critter_x() > GW - 30) { CHECK(!"off the screen"); break; }
    }
    // night: the first touch only wakes it, and does nothing else
    scr_event(0), E.utc += 13 * 3600 + 1800, E.ms += 100000, look(200); CHECK(scr_asleep() && !scr_busy());
    E.ms += 60000, scr_touch(true, 500, 80), look(0); CHECK(!scr_asleep() && scr_now() == S_HOME);
    for (int i = 0; i <= 6; i++) scr_touch(true, 500 - 50 * i, 80), scr_frame(&E, .04f);
    look(30); CHECK(scr_now() == S_HOME && !scr_asleep());
    swipe(500, 200); CHECK(scr_now() == S_CALENDAR);              // awake: works as always
    E.ms += 61000, look(80); CHECK(scr_asleep());
    scr_step(1), look(5); CHECK(!scr_asleep() && scr_now() == S_HOME);     // the button wakes it too
    E.ms += 61000, look(80); CHECK(scr_asleep());
    scr_pick(S_FOCUS), look(5); CHECK(!scr_asleep() && scr_now() == S_FOCUS);
    E.ms += 61000, look(80); CHECK(scr_asleep());
    // tilting it keeps it awake; once asleep it takes no notice
    E.ms += 1000, scr_pick(S_HOME), look(2);
    for (int i = 0; i < 6; i++) E.held = true, E.slope = i % 2 ? .3f : -.3f, look(500);
    CHECK(!scr_asleep() && (cat_act() == CAT_SLIDE || cat_act() == CAT_SIT)); E.held = false, E.slope = 0;
    look(1300); CHECK(!scr_asleep()); look(400); CHECK(scr_asleep());
    look(3000); E.knock = true, look(1), E.knock = false, look(200); CHECK(scr_asleep());    // a knock: it only lifts its head
    E.held = true, E.slope = .6f, look(1); CHECK(!scr_asleep() && scr_now() == S_HOME);      // in your hands it wakes up
    look(50); CHECK(cat_act() == CAT_SLIDE || cat_act() == CAT_SIT); E.held = false, E.slope = 0;
    look(1300); CHECK(!scr_asleep()); look(400); CHECK(scr_asleep());
    E.utc += 8 * 3600, look(60); CHECK(!scr_asleep() && scr_now() == S_HOME);
    E.utc = day, rules_reset();
}

// -- what you set in the control centre ---------------------------------------------------
static void test_prefs(void) {
    char a[PREFS_MAX], b[PREFS_MAX];
    prefs_reset();
    CHECK(prefs_text(a, sizeof(a)) == 0 && !a[0]);                // nothing changed: nothing to keep
    prefs_t usual = g_prefs;
    CHECK(prefs_set("pet", "2") && prefs_set("sleep_from", "1320") && prefs_set("name", "Mr. Fox") && prefs_set("pages", "home,music,focus"));
    CHECK(!prefs_set("pet", "4") && !prefs_set("pet", "") && !prefs_set("pet", "1x") && !prefs_set("pets", "1") && !prefs_set("name", "a\"b") && !prefs_set("name", "much too long a name"));
    CHECK(!prefs_set("pages", "") && !prefs_set("pages", "music") && !prefs_set("pages", "home,music,music") && !prefs_set("pages", "home,") && !prefs_set("pages", "home,musi"));
    prefs_t mine = g_prefs;
    int n = prefs_text(a, sizeof(a));
    CHECK(n == (int)strlen(a) && n < 90);
    prefs_reset(); CHECK(!memcmp(&g_prefs, &usual, sizeof(usual)));
    prefs_read(a); CHECK(!memcmp(&g_prefs, &mine, sizeof(mine)));  // what's kept comes back the same
    prefs_text(b, sizeof(b)); CHECK(!strcmp(a, b));
    prefs_read("nonsense\n=\npet=99\nfuture=3\ncoat=1\n"); CHECK(g_prefs.pet == 2 && g_prefs.coat == 1);   // from a newer or broken one: takes what it understands
    CHECK(prefs_json(b, sizeof(b)) < (int)sizeof(b) && strstr(b, "\"pages\":\"home,music,focus\"") && b[strlen(b) - 1] == '}');
    for (int cut = 0; cut < 40; cut++) prefs_json(b, cut), prefs_text(b, cut);   // too small a place: cut, not written over (the sanitizer looks)

    prefs_reset();
    CHECK(prefs_night(23, 0) && prefs_night(6, 59) && prefs_night(0, 0) && !prefs_night(7, 0) && !prefs_night(22, 59) && !prefs_night(-1, 0));
    g_prefs.sleep_from = 13 * 60, g_prefs.sleep_to = 14 * 60 + 30;  // a nap in the afternoon
    CHECK(prefs_night(13, 0) && prefs_night(14, 29) && !prefs_night(14, 30) && !prefs_night(23, 0));
    g_prefs.sleep_to = g_prefs.sleep_from; CHECK(!prefs_night(13, 0));

    // your own order: swiping follows it, and what you left out isn't there
    static model_t m;
    prefs_reset(), memset(&m, 0, sizeof(m)), scr_model(&m), scr_go(S_WEATHER), frames(3);
    prefs_set("pages", "home,music,focus,claude"), scr_prefs(), frames(3); CHECK(scr_now() == S_HOME);   // the page it was on went away
    static const screen_t MINE[] = {S_MUSIC, S_FOCUS, S_CLAUDE, S_HOME};
    for (int i = 0; i < 4; i++) { swipe(500, 200); CHECK(scr_now() == MINE[i] && !scr_busy()); }
    for (int i = 2; i >= 0; i--) { swipe(200, 500); CHECK(scr_now() == MINE[i]); }
    scr_go(S_PLANES), frames(2); CHECK(scr_now() == S_HOME);
    scr_show(S_FOCUS), look(1); CHECK(scr_now() == S_FOCUS && scr_busy()); look(40); CHECK(!scr_busy());
    prefs_set("pages", "home"), scr_prefs(), frames(2), swipe(500, 200); CHECK(scr_now() == S_HOME && !scr_busy());   // alone there's nowhere to go

    // a hidden page never opens by itself, and neither does one you switched off
    int64_t day = E.utc;
    E.utc = day - day % 86400 + 10 * 3600;
    prefs_set("pages", "home,calendar,claude,music"), g_prefs.auto_song = 0, scr_prefs(), rules_reset(), claude_reset(), look(3);
    m.speaker = true, strcpy(m.music_state, "PLAYING"), strcpy(m.music_title, "One"), scr_model(&m), look(5); CHECK(scr_now() == S_HOME);
    g_prefs.auto_song = 1, scr_prefs(), strcpy(m.music_title, "Two"), scr_model(&m), look(5); CHECK(scr_now() == S_MUSIC);
    prefs_set("pages", "home,calendar"), scr_prefs(), look(3); CHECK(scr_now() == S_HOME);
    strcpy(m.music_title, "Three"), scr_model(&m), look(5); CHECK(scr_now() == S_HOME);
    told(0x100, 'P', "site", 5, E.ms, 1), look(5); CHECK(scr_now() == S_HOME);
    g_prefs.auto_event = 0, scr_prefs(), scr_event(E.utc + 600), look(5); CHECK(scr_now() == S_HOME);
    g_prefs.auto_event = 1, g_prefs.visit_s = 5, scr_prefs(), scr_event(E.utc + 660), look(3); CHECK(scr_now() == S_CALENDAR);
    look(140); CHECK(scr_now() == S_HOME);                         // back after five seconds, as set
    claude_reset(), m.speaker = false, scr_model(&m), scr_event(0);

    // sleep: never, now, and at your own hours
    prefs_reset(), g_prefs.sleep = 0, scr_prefs(), rules_reset(), E.utc += 14 * 3600, E.ms += 200000, look(100); CHECK(!scr_asleep());
    E.utc -= 14 * 3600, scr_sleep(true), look(30); CHECK(scr_asleep());   // in the middle of the day, because you said so
    E.ms += 3600000, look(100); CHECK(scr_asleep());
    scr_sleep(false), look(5); CHECK(!scr_asleep() && scr_now() == S_HOME);
    scr_sleep(true), look(3), scr_touch(true, 300, 80), look(3); CHECK(!scr_asleep());
    prefs_reset(), g_prefs.sleep_from = 9 * 60 + 30, g_prefs.sleep_to = 11 * 60, g_prefs.sleep_after = 15, scr_prefs(), look(2), E.ms += 16000, look(3); CHECK(scr_asleep());
    E.utc += 3600, look(5); CHECK(!scr_asleep());
    scr_sleep(true), look(3), E.utc += 23 * 3600, look(5); CHECK(scr_asleep()); E.utc += 3600, look(5); CHECK(!scr_asleep());   // sent to bed by day: wakes with the next morning

    // every pet, coat, scenery and music picture draws, and the pet stays on its screen
    for (int pet = 0; pet < 4; pet++)
        for (int coat = 0; coat < 6; coat++) {                      // more coats than some have
            g_prefs.pet = pet, g_prefs.coat = coat, g_prefs.scene = pet, g_prefs.visual = coat % 3, prefs_set("name", "WWWWWWWWWWWW"), scr_prefs(), scr_pet("love"), look(20);
            CHECK(cat_act() == CAT_LOVE && cat_x() > 0 && cat_x() < GW);
            for (int i = 0; i < 60; i++) E.slope = sinf(i * .3f), look(4);
            E.slope = 0, look(60), scr_go(S_MUSIC), E.mic = true, look(4), scr_go(S_HOME);
        }
    CHECK(cat_coats(0) == 6 && cat_coats(3) == 4);
    static const char *const ACT[] = {"love", "nap", "play", "wash", "stretch", "run", "sit"};
    for (int i = 0; i < 7; i++) { CHECK(scr_pet(ACT[i])); look(3); }
    CHECK(!scr_pet("bark") && !scr_pet(""));
    E.mic = false, E.utc = day, prefs_reset(), scr_prefs(), rules_reset(), scr_go(S_HOME), look(3);
}

// -- holding it in your hands ------------------------------------------------------------
static int64_t s_tms;
static uint32_t s_trng = 7;
static float noise(float a) { s_trng = s_trng * 1664525u + 1013904223u; return a * (((s_trng >> 8) & 0xffff) / 32767.5f - 1); }
// the sensor as it is on the real bar, a little off. deg: the right end is so far down
#define OFF .02f
static void held(float deg, float shaky, int ms) {
    for (int i = 0; i < ms; i += 20) {
        float r = deg * 3.14159f / 180;
        s_tms += 20;
        tilt_feed(OFF - sinf(r) + noise(.003f) + noise(shaky), .914f * cosf(r) + noise(.003f) + noise(shaky), -.057f + noise(.003f) + noise(shaky), 1, s_tms);
    }
}
static void shake(float g, float hz, int ms) {
    for (int i = 0; i < ms; i += 20) {
        s_tms += 20;
        tilt_feed(OFF + g * sinf(i / 1000.0f * hz * 6.2832f), .914f + noise(.1f), -.057f + noise(.1f), 1, s_tms);
    }
}
#define NEAR(a, b, e) (fabsf((a) - (b)) < (e))
static void test_tilt(void) {
    float rest, moves;
    tilt_reset(), s_tms = 1000;
    CHECK(tilt_slope() == 0);
    float worst = 0;
    for (int i = 0; i < 500; i++) held(0, 0, 200), worst = fmaxf(worst, fabsf(tilt_slope()));
    tilt_state(&rest, &moves);
    CHECK(worst < .006f && NEAR(rest, OFF, .004f) && moves < .006f && !tilt_shakes() && !tilt_held());   // lying still
    held(0, .011f, 60000); CHECK(fabsf(tilt_slope()) < .03f && !tilt_shakes() && !tilt_held() && !tilt_knocks());   // typing next to it
    // bumps on the desk, small to violent: over in a moment, and nobody on it takes a step
    foot_t calm = {0};
    float at = 320, hard[] = {.3f, .8f, 1.5f, 2.5f};
    int moved[4] = {0};
    for (int i = 0; i < 400; i++)
        for (int k = 0; k < 60; k++) {
            float n = k < 5 ? hard[i % 4] : 0;
            s_tms += 20, tilt_feed(OFF + noise(n) + noise(.003f), .914f + noise(n), noise(n), 1, s_tms);
            if (k % 2 && foot_step(&calm, &at, 46, 594, tilt_slope(), false, false, .04f) != FOOT_FREE) moved[i % 4]++, calm.is = FOOT_FREE;
        }
    if (moved[0] + moved[1] + moved[2] + moved[3]) printf("bumps that moved it: %d %d %d %d\n", moved[0], moved[1], moved[2], moved[3]);
    if (tilt_knocks() < 250) printf("bumps felt: %d of 400\n", tilt_knocks());
    CHECK(tilt_knocks() > 250);          // but it's felt, even with hardly a pause in between
    CHECK(!tilt_shakes() && fabsf(tilt_slope()) < .03f && !moved[0] && !moved[1] && !moved[2] && moved[3] < 3);
    // a hand lifts one end, 12 degrees in a quarter of a second: they set off right away
    int64_t from = s_tms;
    for (int i = 1; i <= 12; i++) held(i, .008f, 20);
    while (foot_step(&calm, &at, 46, 594, tilt_slope(), false, false, .04f) == FOOT_FREE && s_tms - from < 2000) held(12, .008f, 40);
    CHECK(s_tms - from < 600); held(0, 0, 3000);
    // tilting: which way, and how much
    held(10, .008f, 800); CHECK(NEAR(tilt_slope(), .174f, .03f) && tilt_held());
    held(-30, .008f, 800); CHECK(NEAR(tilt_slope(), -.5f, .03f));
    held(0, 0, 800); CHECK(fabsf(tilt_slope()) < .03f);
    held(20, .015f, 60000); CHECK(NEAR(tilt_slope(), .342f, .04f) && tilt_held());          // a hand never holds still
    held(0, 0, 3000); CHECK(fabsf(tilt_slope()) < .01f && !tilt_shakes());
    // put on a book: level for now. Taken off again: at once level as before
    held(8, 0, 1000); CHECK(tilt_slope() > .1f);
    held(8, 0, 7000); CHECK(fabsf(tilt_slope()) < .01f);
    held(0, 0, 3000); CHECK(fabsf(tilt_slope()) < .01f);
    held(80, 0, 90000); CHECK(tilt_slope() > .9f && !tilt_held());                          // on its end isn't level, ever. Nobody holds it
    held(0, 0, 3000); CHECK(fabsf(tilt_slope()) < .01f);
    // the other way up
    for (int i = 0; i < 300; i++) s_tms += 20, tilt_feed(OFF + noise(.003f), -.914f, -.057f, -1, s_tms);
    for (int i = 0; i < 40; i++) s_tms += 20, tilt_feed(OFF + .3f, -.87f, -.057f, -1, s_tms);
    CHECK(tilt_slope() > .25f);
    // It stands crooked, its right end 11 degrees up. There nobody walks; in your hands the real level counts.
    tilt_reset(), held(-11, 0, 70000); CHECK(fabsf(tilt_slope()) < .006f && !tilt_held());
    held(-11, .03f, 20000); CHECK(fabsf(tilt_slope()) < .03f);                               // typing doesn't change that
    for (float a = -11; a < 0; a += .3f) held(a, .01f, 20), worst = fmaxf(worst, fabsf(tilt_slope()));
    held(0, .01f, 5000); CHECK(worst < .03f && fabsf(tilt_slope()) < .03f);                  // picked up and held straight
    held(8, .01f, 1000); CHECK(NEAR(tilt_slope(), .139f, .03f)); held(-8, .01f, 1000); CHECK(NEAR(tilt_slope(), -.139f, .04f));
    held(-11, 0, 2200); CHECK(fabsf(tilt_slope()) < .006f);                                  // back where it was
    held(-20, .01f, 300); CHECK(tilt_slope() < -.08f); held(-20, .01f, 3000); CHECK(tilt_slope() < -.3f);
    held(-11, 0, 2200); CHECK(fabsf(tilt_slope()) < .006f);
    // shaking
    tilt_reset(), held(0, 0, 3000);
    shake(1.4f, 4, 1500), held(0, 0, 2000); CHECK(tilt_shakes() == 1);
    held(0, 0, 3000), shake(2.5f, 6, 2000), held(0, 0, 3000); CHECK(tilt_shakes() == 2);
    shake(.35f, 3, 3000), held(0, 0, 3000); CHECK(tilt_shakes() == 2);                        // rocking it isn't shaking
    shake(1.5f, 4, 240), held(0, 0, 3000); CHECK(tilt_shakes() == 2);                         // one jerk
    s_tms += 60000, held(0, 0, 100); CHECK(tilt_shakes() == 2 && fabsf(tilt_slope()) < .05f); // after a pause
    tilt_pretend(.4f, false, false, 500); CHECK(tilt_slope() == .4f && tilt_held()); held(0, 0, 600); CHECK(fabsf(tilt_slope()) < .01f);
    tilt_pretend(0, true, true, 1); CHECK(tilt_shakes() == 3 && !tilt_held());

    // Two real minutes on the real desk: in somebody's hands, put down at 7 s, knocks at 11 and 70 to 72 s, somebody
    // typing and leaning on the desk in between, picked up again at 101 s.
    FILE *rec = fopen("tests/desk.txt", "r");
    CHECK(rec);
    int a[3], n = 0, knocks = 0, early = 0, other = 0, hands = 0, steps = 0;
    foot_t real = {0};
    float rx = 320;
    tilt_reset(), s_tms = 1000;
    while (rec && fscanf(rec, "%d %d %d", a, a + 1, a + 2) == 3) {
        float t = ++n * .02f;
        s_tms += 20, tilt_feed(a[0] / 1000.0f, a[1] / 1000.0f, a[2] / 1000.0f, 1, s_tms);
        if (tilt_knocks() != knocks) {
            knocks = tilt_knocks();
            if (fabsf(t - 11) < .2f || (t > 70.3f && t < 72.3f)) early++;
            else if (t > 7 && t < 101) other++;
        }
        hands += tilt_held() && (t < 7 || t > 101);
        if (t > 7 && t < 101) steps += tilt_held() || (n % 2 && foot_step(&real, &rx, 46, 594, tilt_slope(), false, false, .04f) != FOOT_FREE);
    }
    if (rec) fclose(rec);
    CHECK(n == 6000 && early == 3 && !other && !steps && !tilt_shakes() && hands > 800);

    // somebody standing on it
    foot_t f = {0};
    float x = 320;
#define GO(slope, secs) for (float q = 0; q < (secs); q += .04f) foot_step(&f, &x, 46, 594, slope, false, false, .04f)
    GO(.03f, 5); CHECK(x == 320 && f.is == FOOT_FREE);
    GO(.12f, 1); CHECK(f.is == FOOT_WALK && x > 360 && x < 430);
    GO(.12f, 9); CHECK(x == 594 && f.is == FOOT_WALK && f.v == 0);                            // waits at the end
    GO(-.12f, 1); CHECK(x < 570 && f.is == FOOT_WALK);
    GO(0, .1f); CHECK(f.is == FOOT_FREE);
    x = 320; GO(-.5f, .5f); CHECK(f.is == FOOT_SLIDE && f.v < -200);
    GO(-.5f, 4); CHECK(x == 46 && f.v == 0 && f.is == FOOT_SLIDE);
    GO(0, .3f); CHECK(f.is == FOOT_SHAKE); GO(0, 1); CHECK(f.is == FOOT_FREE && x == 46);
    foot_step(&f, &x, 46, 594, 0, true, false, .04f); CHECK(f.is == FOOT_DIZZY); GO(0, 3); CHECK(f.is == FOOT_DIZZY); GO(0, .4f); CHECK(f.is == FOOT_FREE);
    for (int i = 0; i < 50; i++) foot_step(&f, &x, 46, 594, .1f, false, true, .04f);
    CHECK(f.is == FOOT_FREE);                                                                 // asleep: that's nothing
    for (int i = 0; i < 5; i++) foot_step(&f, &x, 46, 594, .2f, false, true, .04f);
    CHECK(f.is == FOOT_WALK);

    // the cat and the creature themselves
    cat_init(3), cat_range(46, GW - 46), cat_night(false), critter_init(4);
#define PETS(slope, secs) for (float q = 0; q < (secs); q += .04f) cat_tilt(slope, false), cat_step(.04f), critter_tilt(slope, false), critter_step(.04f, false, false)
    PETS(0, 3); PETS(.5f, 3); CHECK(cat_x() > 590 && critter_x() > 595 && cat_act() == CAT_SIT && critter_act() == CR_LOOK);
    PETS(-.5f, .5f); CHECK(cat_act() == CAT_SLIDE && critter_act() == CR_SLIDE && cat_x() < 580);
    PETS(-.5f, 3); CHECK(cat_x() < 50 && critter_x() < 45);
    PETS(0, .3f); CHECK(cat_act() == CAT_SHAKE && critter_act() == CR_SHAKE);
    PETS(0, 1.2f); CHECK(cat_act() == CAT_SIT && critter_act() == CR_LOOK);
    PETS(.15f, 1); CHECK((cat_act() == CAT_WALK || cat_act() == CAT_RUN) && cat_x() > 100 && critter_x() > 100);
    PETS(0, .2f); cat_tilt(0, true), cat_step(.04f), critter_tilt(0, true), critter_step(.04f, false, false); CHECK(cat_act() == CAT_DIZZY && critter_act() == CR_DIZZY);
    PETS(0, 3.4f); CHECK(cat_act() == CAT_SIT && critter_act() == CR_LOOK);
    // at work it stays at its laptop and holds on; then it goes on working
    critter_job(CR_TYPE, 152); PETS(0, 6); CHECK(critter_there() && critter_act() == CR_TYPE);
    PETS(.12f, 2); CHECK(critter_act() == CR_TYPE && critter_x() == 152);
    PETS(.5f, 2); CHECK(critter_act() == CR_HOLD && critter_there() && critter_x() == 152);
    critter_job(CR_CALL, 152); PETS(.5f, .2f); CHECK(critter_act() == CR_HOLD);
    PETS(0, .3f); CHECK(critter_act() == CR_SHAKE); PETS(0, 1); CHECK(critter_act() == CR_CALL && critter_x() == 152);
    critter_job(CR_NAP, 152); PETS(0, 1); CHECK(critter_act() == CR_NAP); PETS(.1f, 2); CHECK(critter_act() == CR_NAP && critter_x() == 152);
    PETS(.6f, 2); CHECK(critter_x() > 595); PETS(0, 8); CHECK(critter_act() == CR_NAP && critter_x() == 152);     // back to bed
    PETS(.6f, 2); critter_job(CR_TYPE, 152); PETS(.6f, 2); CHECK(!critter_there() && critter_x() > 595);          // can't get up there
    PETS(0, 8); CHECK(critter_there() && critter_act() == CR_TYPE); critter_free();
    // A knock wakes them, or gets them going when they just sit about. Busy, they don't care.
    PETS(0, 1); cat_do(CAT_SLEEP, 90), critter_job(CR_NAP, 152); PETS(0, 8); critter_free(); PETS(0, .2f); CHECK(cat_act() == CAT_SLEEP);
    cat_wake(), critter_wake(); CHECK(cat_act() == CAT_PERK && critter_act() == CR_PERK);
    PETS(0, 1.8f); CHECK(cat_act() == CAT_STRETCH); PETS(0, 1.7f); CHECK(cat_act() == CAT_WALK || cat_act() == CAT_HUNT);
    cat_wake(); CHECK(cat_act() == CAT_WALK || cat_act() == CAT_HUNT);
    for (int i = 0; i < 20; i++) {
        cat_do(i % 2 ? CAT_SIT : CAT_WASH, 30); PETS(0, .4f); float was = cat_x(); cat_wake(); CHECK(cat_act() == CAT_ALERT);
        PETS(0, 1); cat_wake(); CHECK(cat_act() == CAT_ALERT && cat_x() == was); PETS(0, 2.5f); CHECK(cat_act() == CAT_WALK || cat_act() == CAT_HUNT);
    }
    critter_job(CR_TYPE, 152); PETS(0, 6); critter_wake(); CHECK(critter_act() == CR_TYPE);
    critter_job(CR_NAP, 152); PETS(0, 1); critter_wake(); CHECK(critter_act() == CR_PERK && critter_there()); PETS(0, 2.2f); CHECK(critter_act() == CR_NAP);
    cat_do(CAT_SLEEP, 90), cat_night(true), cat_wake(); PETS(0, 2); CHECK(cat_act() == CAT_ALERT); PETS(0, 200); CHECK(cat_act() == CAT_SLEEP || cat_act() == CAT_WALK || cat_act() == CAT_SIT || cat_act() == CAT_STRETCH);
    cat_do(CAT_SLEEP, 90); PETS((cat_x() > 320 ? -.5f : .5f), .4f); cat_wake(); CHECK(cat_act() == CAT_SLIDE); PETS(0, 4); critter_free();
    // hours in the hands of a child
    float slope = 0, to = 0;
    bool fine = true;
    for (int i = 0; i < 400000 && fine; i++) {
        if (i % 37 == 0) to = noise(1) * (i % 5 ? .4f : 1.1f);
        slope += (to - slope) * .15f;
        bool s = i % 911 == 0;
        cat_tilt(slope, s), critter_tilt(slope, s);
        if (i % 173 == 0) cat_wake(), critter_wake();
        if (i % 613 == 0) cat_touch(i % 640, 80), critter_touch(i % 640);
        if (i % 1700 == 0) critter_job(i % 3400 ? CR_TYPE : CR_PARTY, 152); else if (i % 2900 == 0) critter_free();
        cat_night(i / 5000 % 3 == 0), cat_step(.04f), critter_step(.04f, i / 5000 % 3 == 0, i / 700 % 2);
        fine = cat_x() >= 46 && cat_x() <= GW - 46 && critter_x() >= 40 && critter_x() <= GW - 40;
        if (i % 401 == 0) cat_draw(158, .82f, 1), critter_draw(150, 4.4f, 0);
    }
    CHECK(fine);
}

int main(int argc, char **argv) {
    prefs_reset();
    CHECK(g_init(file("main/fonts/Montserrat-Medium.ttf"), file("main/fonts/Montserrat-Bold.ttf")));
    test_text();
    test_iso();
    test_webform();
    test_feeds_edge();
    test_focus();
    test_touch();
    test_spectrum();
    test_orient();
    test_rules();
    test_claude(argc > 1 ? argv[1] : "build-host/pics");
    test_line();
    test_pages();
    test_prefs();
    test_tilt();
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
