// Wi-Fi and the setup hotspot.
#pragma once
#include <stdbool.h>

typedef enum { NET_SETUP, NET_JOINING, NET_NO_WIFI, NET_ONLINE } net_status_t;

void net_start(void);                  // opens the setup hotspot when no Wi-Fi is saved
net_status_t net_status(void);
bool net_online(void);
const char *net_setup_ssid(void);      // "Deskbar-setup"
const char *net_setup_password(void);  // fresh 8 digits each time setup opens
const char *net_wifi_problem(void);    // "wrong password?", "network not found", ...
void net_open_setup(void);             // restart into the setup hotspot
bool net_setup_busy(void);             // a phone is on the hotspot
