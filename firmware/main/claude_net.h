// Listens for the laptop's messages (claude.h) on the home Wi-Fi: UDP port 8788.
#pragma once
#include <stdbool.h>
#include "claude.h"

void claude_net_start(void);
bool claude_net_key(const char *hex);   // over USB: the key shared with the laptop; "" forgets it
int claude_net_heard(void);             // messages accepted since start

void app_claude(const claude_msg_t *m); // in main.c
