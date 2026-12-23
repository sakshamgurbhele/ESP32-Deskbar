#include "settings.h"

#include <string.h>
#include "nvs.h"

settings_t g_set = {.town = "Dublin", .team = "Barcelona", .flip = true, .side = 1};

#define NS "deskbar"
static const struct { const char *key; char *at; size_t n; } STR[] = {
    {"ssid", g_set.ssid, sizeof(g_set.ssid)}, {"pass", g_set.pass, sizeof(g_set.pass)}, {"town", g_set.town, sizeof(g_set.town)},
    {"team", g_set.team, sizeof(g_set.team)}, {"speaker", g_set.speaker, sizeof(g_set.speaker)}, {"ics", g_set.ics, sizeof(g_set.ics)},
    {"zone", g_set.tz, sizeof(g_set.tz)}, {"team_id", g_set.team_id, sizeof(g_set.team_id)},
    {"claude", g_set.claude, sizeof(g_set.claude)},
    {"team_name", g_set.team_name, sizeof(g_set.team_name)}, {"team_lg", g_set.team_league, sizeof(g_set.team_league)},
};
#define N_STR (sizeof(STR) / sizeof(STR[0]))

void settings_load(void) {
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return;
    for (size_t i = 0; i < N_STR; i++) {
        size_t n = STR[i].n;
        nvs_get_str(h, STR[i].key, STR[i].at, &n);
    }
    uint8_t b;
    if (nvs_get_u8(h, "flip", &b) == ESP_OK) g_set.flip = b;
    if (nvs_get_u8(h, "joined", &b) == ESP_OK) g_set.joined = b;
    if (nvs_get_u8(h, "place", &b) == ESP_OK) g_set.place_ok = b;
    nvs_get_i32(h, "lat", &g_set.lat_e4);
    nvs_get_i32(h, "lon", &g_set.lon_e4);
    nvs_get_i32(h, "side", &g_set.side);
    if (g_set.side != 3) g_set.side = 1;
    nvs_close(h);
}

bool settings_save(void) {
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return false;
    bool ok = true;
    for (size_t i = 0; i < N_STR; i++) ok &= nvs_set_str(h, STR[i].key, STR[i].at) == ESP_OK;
    ok &= nvs_set_u8(h, "flip", g_set.flip) == ESP_OK && nvs_set_u8(h, "place", g_set.place_ok) == ESP_OK;
    ok &= nvs_set_u8(h, "joined", g_set.joined) == ESP_OK;
    ok &= nvs_set_i32(h, "lat", g_set.lat_e4) == ESP_OK && nvs_set_i32(h, "lon", g_set.lon_e4) == ESP_OK && nvs_set_i32(h, "side", g_set.side) == ESP_OK;
    ok = ok && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}
