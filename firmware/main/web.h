// The control centre's web server, on your own Wi-Fi: http://deskbar.local
#pragma once
void web_start(void);   // once, when the bar is on your Wi-Fi
void web_pair(void);    // show the way in on the bar: a code to scan or type
void web_check(void);  // answer every question once and print how that went, for tools/bar.py web
void web_tick(void);    // the main loop: only it may write flash
