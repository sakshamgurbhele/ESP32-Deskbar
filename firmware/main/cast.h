// Talks straight to a Google Home / Nest speaker on your Wi-Fi: shows what it's
// playing, and pauses, skips or changes the volume when you tap. Never starts sound.
#pragma once
#include "screens.h"
void cast_start(void);
void cast_do(music_cmd_t c, float v);
void cast_prefer(const char *name);              // use this speaker from now on, "" = whichever it finds
int cast_look(char name[][40], int max);         // asks around for 3 seconds: which ones are there?
