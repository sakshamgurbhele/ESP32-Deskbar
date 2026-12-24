#include "tz.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdio.h>
#include "model.h"

#define CET "CET-1CEST,M3.5.0,M10.5.0/3"
#define EET "EET-2EEST,M3.5.0/3,M10.5.0/4"
#define UK "GMT0BST,M3.5.0/1,M10.5.0"

static const struct { const char *name, *rule; } ZONES[] = {
    {"UTC", "UTC0"}, {"Etc/UTC", "UTC0"}, {"GMT", "UTC0"},
    {"Europe/Dublin", "GMT0IST,M3.5.0/1,M10.5.0"}, {"Europe/London", UK}, {"Europe/Belfast", UK},
    {"GMT Standard Time", UK}, {"Europe/Lisbon", "WET0WEST,M3.5.0/1,M10.5.0"}, {"Atlantic/Reykjavik", "UTC0"},
    {"Europe/Paris", CET}, {"Europe/Madrid", CET}, {"Europe/Berlin", CET}, {"Europe/Rome", CET},
    {"Europe/Amsterdam", CET}, {"Europe/Brussels", CET}, {"Europe/Vienna", CET}, {"Europe/Zurich", CET},
    {"Europe/Stockholm", CET}, {"Europe/Oslo", CET}, {"Europe/Copenhagen", CET}, {"Europe/Prague", CET},
    {"Europe/Warsaw", CET}, {"Europe/Budapest", CET}, {"Europe/Belgrade", CET}, {"Europe/Zagreb", CET},
    {"Europe/Bratislava", CET}, {"Europe/Ljubljana", CET}, {"Europe/Luxembourg", CET}, {"Europe/Malta", CET},
    {"W. Europe Standard Time", CET}, {"Romance Standard Time", CET}, {"Central Europe Standard Time", CET},
    {"Europe/Riga", EET}, {"Europe/Vilnius", EET}, {"Europe/Tallinn", EET}, {"Europe/Athens", EET}, {"Europe/Helsinki", EET}, {"Europe/Kiev", EET}, {"Europe/Kyiv", EET},
    {"Europe/Bucharest", EET}, {"Europe/Sofia", EET}, {"Europe/Istanbul", "TRT-3"}, {"Europe/Moscow", "MSK-3"},
    {"Asia/Kolkata", "IST-5:30"}, {"Asia/Calcutta", "IST-5:30"}, {"India Standard Time", "IST-5:30"},
    {"Asia/Dubai", "GST-4"}, {"Asia/Karachi", "PKT-5"}, {"Asia/Dhaka", "BDT-6"}, {"Asia/Kathmandu", "NPT-5:45"},
    {"Asia/Singapore", "SGT-8"}, {"Asia/Hong_Kong", "HKT-8"}, {"Asia/Shanghai", "CST-8"}, {"Asia/Tokyo", "JST-9"},
    {"Asia/Seoul", "KST-9"}, {"Asia/Bangkok", "ICT-7"},
    {"Australia/Sydney", "AEST-10AEDT,M10.1.0,M4.1.0/3"}, {"Australia/Melbourne", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
    {"Pacific/Auckland", "NZST-12NZDT,M9.5.0,M4.1.0/3"},
    {"America/New_York", "EST5EDT,M3.2.0,M11.1.0"}, {"Eastern Standard Time", "EST5EDT,M3.2.0,M11.1.0"},
    {"America/Toronto", "EST5EDT,M3.2.0,M11.1.0"}, {"America/Chicago", "CST6CDT,M3.2.0,M11.1.0"},
    {"Central Standard Time", "CST6CDT,M3.2.0,M11.1.0"}, {"America/Denver", "MST7MDT,M3.2.0,M11.1.0"},
    {"America/Phoenix", "MST7"}, {"America/Los_Angeles", "PST8PDT,M3.2.0,M11.1.0"},
    {"Pacific Standard Time", "PST8PDT,M3.2.0,M11.1.0"}, {"America/Sao_Paulo", "BRT3"},
    {"Africa/Johannesburg", "SAST-2"}, {"Africa/Lagos", "WAT-1"}, {"Africa/Nairobi", "EAT-3"},
};

const char *tz_posix(const char *iana) {
    for (size_t i = 0; iana && i < sizeof(ZONES) / sizeof(ZONES[0]); i++)
        if (!strcmp(ZONES[i].name, iana)) return ZONES[i].rule;
    return NULL;
}

int64_t civil_days(int y, int m, int d) {
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const int yoe = y - era * 400;
    const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    return (int64_t)era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

void civil_from_days(int64_t z, int *y, int *m, int *d) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int doe = (int)(z - era * 146097);
    const int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp + (mp < 10 ? 3 : -9);
    *y = (int)(yoe + era * 400) + (*m <= 2);
}

// Only the feeds task uses the C library's zone, so switching it here is safe.
static void use(const char *posix) {
    static char now[48];
    if (!posix) posix = "UTC0";
    if (!strcmp(now, posix)) return;
    strncpy(now, posix, sizeof(now) - 1);
    setenv("TZ", now, 1);
    tzset();
}

int tz_offset(int64_t utc, const char *posix) {
    use(posix);
    time_t t = (time_t)utc;
    struct tm l;
    localtime_r(&t, &l);
    int64_t wall = civil_days(l.tm_year + 1900, l.tm_mon + 1, l.tm_mday) * 86400 + l.tm_hour * 3600 + l.tm_min * 60 + l.tm_sec;
    return (int)(wall - utc);
}

int64_t tz_to_utc(int64_t wall, const char *posix) {
    int off = tz_offset(wall, posix);  // close enough to pick the side, then settle it
    int64_t utc = wall - off;
    off = tz_offset(utc, posix);
    return wall - off;
}

int64_t model_iso_to_epoch(const char *iso) {
    int y, mo, d, h = 0, mi = 0, s = 0;
    if (!iso || sscanf(iso, "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &s) < 3) return 0;
    int64_t t = civil_days(y, mo, d) * 86400 + h * 3600 + mi * 60 + s;
    const char *tz = strchr(iso, 'T') ? strpbrk(strchr(iso, 'T'), "+-") : NULL;
    int oh, om;
    if (tz && sscanf(tz + 1, "%d:%d", &oh, &om) == 2) t += (*tz == '+' ? -1 : 1) * (oh * 3600 + om * 60);
    return t;
}
