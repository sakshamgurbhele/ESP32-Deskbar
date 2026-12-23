// Runs one feed parser on a file and prints what it found (see tests/compare_feeds.py).
#define _DARWIN_C_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "feeds.h"
#include "ical.h"
#include "tz.h"

static char *slurp(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) exit(2);
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    char *b = malloc(n + 1);
    b[fread(b, 1, n, f)] = 0;
    fclose(f);
    return b;
}
static void show(const char *k, const match_t *m) {
    if (m->valid) printf("%s %s %s %d-%d %s %s %lld [%s v %s] #%06x #%06x\n", k, m->state, m->home, m->home_score, m->away_score, m->away, m->league, (long long)m->start, m->home_name, m->away_name, m->home_rgb, m->away_rgb);
    else printf("%s none\n", k);
}
int main(int c, char **v) {
    if (c < 3) return 2;
    static model_t m;
    char *t = slurp(v[2]), tz[40], lg[24] = "";
    if (!strcmp(v[1], "ics")) {
        ical_event_t e[200];
        int n = ical_expand(t, atoll(v[3]), atoll(v[4]), tz_posix(v[5]), e, 200);
        for (int i = 0; i < n; i++) printf("%lld %lld %d %s\n", (long long)e[i].start, (long long)e[i].end, e[i].all_day, e[i].title);
    } else if (!strcmp(v[1], "weather")) {
        printf("%d ", feed_weather(t, &m, tz, sizeof(tz)));
        printf("%d feels %d %s/%s %d/%d rain %d wind %d sun %.5s-%.5s %s %d\n", m.temp, m.feels, m.weather_label, m.weather_icon, m.high, m.low, m.rain3h, m.wind, m.sunrise, m.sunset, tz, m.tz_offset);
        for (int i = 0; i < m.n_wx_days; i++) printf("%s %s %d/%d %d%%\n", m.wx_days[i].day, m.wx_days[i].icon, m.wx_days[i].high, m.wx_days[i].low, m.wx_days[i].rain);
    } else if (!strcmp(v[1], "place")) {
        feed_place_t p; printf("%d %.4f %.4f %s %s\n", feed_place(t, &p), p.lat, p.lon, p.name, p.tz);
    } else if (!strcmp(v[1], "team")) {
        feed_team_t p; printf("%d %s %s %s\n", feed_team(t, "Barcelona", &p), p.id, p.league, p.name);
    } else if (!strcmp(v[1], "fixtures")) {
        printf("%d ", feed_fixtures(t, false, &m, lg, sizeof(lg))); printf("%s ", lg); show("next", &m.fb_next);
    } else if (!strcmp(v[1], "results")) {
        printf("%d ", feed_fixtures(t, true, &m, lg, sizeof(lg))); show("last", &m.fb_last);
    } else if (!strcmp(v[1], "board")) {
        printf("%d live %d\n", feed_scoreboard(t, "83", atoll(v[3]), 0, &m), m.fb_live); show("mine", &m.fb_match);
        for (int i = 0; i < m.fb_n; i++) show("other", &m.fb_list[i]);
    } else if (!strcmp(v[1], "table")) {
        printf("%d rank %d of %d\n", feed_table(t, "83", &m), m.fb_table_rank, m.fb_table_size);
        for (int i = 0; i < m.fb_table_n; i++) printf("%d %s %s %d %d %d %d\n", m.fb_table[i].rank, m.fb_table[i].abbr, m.fb_table[i].name, m.fb_table[i].played, m.fb_table[i].gd, m.fb_table[i].points, m.fb_table[i].mine);
    } else if (!strcmp(v[1], "planes")) {
        double la, lo; printf("%d ", feed_planes(t, &m, &la, &lo)); printf("%d up %d ground, near %s %s %s %d ft %.1f nm %s at %.3f %.3f\n", m.pl_count, m.pl_ground, m.pl_near.callsign, m.pl_near.airline, m.pl_near.type_name, m.pl_near.alt, m.pl_near.dist, m.pl_near.dir, la, lo);
        for (int i = 0; i < m.pl_n; i++) printf("  %s %s %d %.1f\n", m.pl_list[i].callsign, m.pl_list[i].type, m.pl_list[i].alt, m.pl_list[i].dist);
    }
    free(t);
}
