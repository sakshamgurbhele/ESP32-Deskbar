// The Google Home code (main/cast.c) against a pretend speaker.
#define _DARWIN_C_SOURCE
#include "../main/cast.c"

int64_t shim_us;
int shim_verbose;
settings_t g_set;
static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

static uint8_t s_wire[1 << 20], s_sent[1 << 16];
static int s_wire_n, s_wire_at, s_sent_n, s_chunk = 7, s_updates;
static model_t s_ui;
static bool s_on = true;
bool net_online(void) { return s_on; }
void shim_wait(unsigned ms) { shim_us += ms * 1000LL; }
void app_music_state(const model_t *m) { s_ui = *m, s_updates++; }
static char s_url[400];
uint32_t sched_art(const char *u) { snprintf(s_url, sizeof(s_url), "%s", u); return u[0] ? 1 : 0; }
static mdns_result_t *s_found;
int mdns_query_ptr(const char *a, const char *b, uint32_t ms, size_t n, mdns_result_t **o) { (void)a, (void)b, (void)ms, (void)n; *o = s_found; return 0; }
int mbedtls_ssl_write(mbedtls_ssl_context *s, const unsigned char *b, size_t n) { (void)s; if (n > 50) n = 50; memcpy(s_sent + s_sent_n, b, n); s_sent_n += n; return (int)n; }
int mbedtls_ssl_read(mbedtls_ssl_context *s, unsigned char *b, size_t n) {
    (void)s;
    if (s_wire_at >= s_wire_n) return MBEDTLS_ERR_SSL_TIMEOUT;
    if ((int)n > s_chunk) n = s_chunk;
    if ((int)n > s_wire_n - s_wire_at) n = s_wire_n - s_wire_at;
    memcpy(b, s_wire + s_wire_at, n), s_wire_at += n;
    return (int)n;
}
static void say(const char *from, const char *ns, const char *json) {  // the speaker sends this
    uint8_t *p = s_wire + s_wire_n + 4;
    *p++ = 8, *p++ = 0;
    p = field(p, 2, from), p = field(p, 3, "*"), p = field(p, 4, ns);
    *p++ = 40, *p++ = 0;
    p = field(p, 6, json);
    int n = p - (s_wire + s_wire_n) - 4;
    uint8_t *h = s_wire + s_wire_n;
    h[0] = n >> 24, h[1] = n >> 16, h[2] = n >> 8, h[3] = n;
    s_wire_n += n + 4;
}
static bool listen(void) { bool ok = true; while (ok && s_wire_at < s_wire_n) ok = pump(); return ok; }
static bool sent(const char *what) { return memmem(s_sent, s_sent_n, what, strlen(what)) != NULL; }
#define APP "{\"type\":\"RECEIVER_STATUS\",\"requestId\":1,\"status\":{\"volume\":{\"level\":0.45},\"applications\":[{\"appId\":\"CC32E753\",\"displayName\":\"Spotify\",\"transportId\":\"abc-123\",\"namespaces\":[{\"name\":\"urn:x-cast:com.google.cast.media\"}]}]}}"
#define SONG(state) "{\"type\":\"MEDIA_STATUS\",\"status\":[{\"mediaSessionId\":7,\"playerState\":\"" state "\",\"currentTime\":12.5,\"supportedMediaCommands\":514511,\"media\":{\"duration\":200,\"metadata\":{\"title\":\"D\\u00e9j\\u00e0 Vu \\ud83c\\udfb5\",\"artist\":\"Beyonc\\u00e9\"}}}]}"

int main(void) {
    cast_start();
    // exactly the bytes the earlier Python client sent to a real speaker
    static const uint8_t WANT[] = {0,0,0,0x5a, 8,0, 0x12,14,'s','e','n','d','e','r','-','d','e','s','k','b','a','r', 0x1a,10,'r','e','c','e','i','v','e','r','-','0',
        0x22,39,'u','r','n',':','x','-','c','a','s','t',':','c','o','m','.','g','o','o','g','l','e','.','c','a','s','t','.','t','p','.','h','e','a','r','t','b','e','a','t',
        0x28,0, 0x32,15,'{','"','t','y','p','e','"',':','"','P','I','N','G','"','}'};
    CHECK(send("receiver-0", "tp.heartbeat", "{\"type\":\"PING\"}"));
    CHECK(s_sent_n == sizeof(WANT) && !memcmp(s_sent, WANT, sizeof(WANT)));

    s_sent_n = 0;
    say("receiver-0", "urn:x-cast:com.google.cast.receiver", APP);
    CHECK(listen());
    CHECK(sent("abc-123") && sent("CONNECT") && sent("GET_STATUS"));
    CHECK(s_ui.music_vol > .44f && s_ui.music_vol < .46f && !strcmp(s_ui.music_app, "Spotify"));
    say("abc-123", "urn:x-cast:com.google.cast.media", SONG("PLAYING"));
    CHECK(listen());
    CHECK(!strcmp(s_ui.music_title, "D\u00e9j\u00e0 Vu ") && !strcmp(s_ui.music_artist, "Beyonc\u00e9") && !strcmp(s_ui.music_state, "PLAYING"));
    CHECK(s_ui.speaker_next && s_ui.speaker_prev && s_session == 7);

    s_sent_n = 0;
    say("receiver-0", "urn:x-cast:com.google.cast.tp.heartbeat", "{\"type\":\"PING\"}");
    CHECK(listen() && sent("PONG"));
    s_sent_n = 0; CHECK(command(M_TOGGLE, 0) && sent("\"PAUSE\"") && sent("\"mediaSessionId\":7"));
    s_sent_n = 0; CHECK(command(M_NEXT, 0) && sent("\"jump\":1}"));
    s_sent_n = 0; CHECK(command(M_PREV, 0) && sent("\"jump\":-1}"));
    s_sent_n = 0; CHECK(command(M_VOLUME, .5f) && sent("\"level\":0.50"));
    s_sent_n = 0; CHECK(command(M_VOLUME, 7) && sent("\"level\":1.00"));
    s_sent_n = 0; CHECK(command(M_MUTE, 0) && sent("\"muted\":true") && s_ui.music_muted);
    s_sent_n = 0; CHECK(command(M_VOLUME, .3f) && sent("\"muted\":false") && sent("\"level\":0.30") && !s_ui.music_muted);
    s_sent_n = 0; CHECK(command(M_SEEK, 61.5f) && sent("\"SEEK\"") && sent("\"currentTime\":61.5"));

    // covers: a sensible size, only over https, never from an address on the home network
#define COVER(list, want) do { cJSON *j = cJSON_Parse(list); cover(j); cJSON_Delete(j); CHECK(!strcmp(s_url, want)); } while (0)
    COVER("[{\"url\":\"https://i.scdn.co/image/ab67616d0000b2731234\",\"width\":640},{\"url\":\"https://i.scdn.co/image/small\",\"width\":64}]", "https://i.scdn.co/image/ab67616d00001e021234");
    COVER("[{\"url\":\"https://x.com/64\",\"width\":64},{\"url\":\"https://x.com/300\",\"width\":300},{\"url\":\"https://x.com/900\",\"width\":900}]", "https://x.com/300");
    COVER("[{\"url\":\"https://lh3.googleusercontent.com/abc=w60-h60-l90-rj\"}]", "https://lh3.googleusercontent.com/abc=w300-h300-l90-rj");
    COVER("[{\"url\":\"https://lh3.googleusercontent.com/abc\"}]", "https://lh3.googleusercontent.com/abc=w300-h300-l90-rj");
    COVER("[{\"url\":\"https://i.ytimg.com/vi/x/hqdefault.jpg\"}]", "https://i.ytimg.com/vi/x/mqdefault.jpg");
    COVER("[{\"url\":\"http://example.com/a.jpg\"}]", "https://example.com/a.jpg");
    COVER("[{\"url\":\"http://192.168.1.5:80/a.jpg\"}]", "");
    COVER("[]", "");
    COVER("null", "");

    // a progress update without the title keeps the title
    say("abc-123", "urn:x-cast:com.google.cast.media", "{\"type\":\"MEDIA_STATUS\",\"status\":[{\"mediaSessionId\":7,\"playerState\":\"PAUSED\",\"currentTime\":40}]}");
    CHECK(listen() && !strcmp(s_ui.music_artist, "Beyonc\u00e9") && !strcmp(s_ui.music_state, "PAUSED"));
    s_sent_n = 0; CHECK(command(M_TOGGLE, 0) && sent("\"PLAY\""));

    // Bluetooth: no song, but it can skip
    say("receiver-0", "urn:x-cast:com.google.cast.receiver", "{\"type\":\"RECEIVER_STATUS\",\"status\":{\"volume\":{\"level\":0.19,\"muted\":true},\"applications\":[{\"appId\":\"89EA58C1\",\"displayName\":\"Bluetooth Audio\",\"transportId\":\"bt-1\",\"namespaces\":[{\"name\":\"urn:x-cast:com.google.cast.media\"}]}]}}");
    say("bt-1", "urn:x-cast:com.google.cast.media", "{\"type\":\"MEDIA_STATUS\",\"status\":[{\"mediaSessionId\":1,\"playerState\":\"PLAYING\",\"supportedMediaCommands\":49,\"media\":{\"metadata\":{\"title\":\"Bluetooth Audio\"}}}]}");
    CHECK(listen() && listen() && s_ui.music_bt && s_ui.music_muted && s_ui.speaker_next && s_ui.speaker_prev && !s_ui.speaker_seek && !s_ui.music_art);

    // the music app closes; the clock screen is not a song
    say("receiver-0", "urn:x-cast:com.google.cast.receiver", "{\"type\":\"RECEIVER_STATUS\",\"status\":{\"volume\":{\"level\":0.3},\"applications\":[{\"appId\":\"E8C28D3C\",\"displayName\":\"Backdrop\",\"isIdleScreen\":true,\"transportId\":\"x\"}]}}");
    CHECK(listen() && !s_ui.music_title[0] && !strcmp(s_ui.music_state, "IDLE") && !s_transport[0]);
    s_sent_n = 0; CHECK(command(M_TOGGLE, 0) && s_sent_n == 0);  // nothing playing: never starts sound

    // odd messages don't break it
    const char *odd[] = {"", "{", "[]", "{\"type\":5}", "{\"type\":\"MEDIA_STATUS\"}", "{\"type\":\"MEDIA_STATUS\",\"status\":[null]}", "{\"type\":\"RECEIVER_STATUS\",\"status\":7}",
                         "{\"type\":\"MEDIA_STATUS\",\"status\":[{\"playerState\":\"A-STATE-NAME-THAT-IS-TOO-LONG\",\"media\":{\"metadata\":[1]}}]}"};
    for (size_t i = 0; i < sizeof(odd) / sizeof(odd[0]); i++) say("abc", "x", odd[i]);
    CHECK(listen());
    say("receiver-0", "urn:x-cast:com.google.cast.tp.connection", "{\"type\":\"CLOSE\"}");
    CHECK(!listen());  // the speaker hung up
    srand(4);
    for (int k = 0; k < 20000; k++) {  // garbage
        int n = rand() % 60;
        uint8_t *g = malloc(n ? n : 1);
        for (int i = 0; i < n; i++) g[i] = rand();
        message(g, n);
        free(g);
    }
    s_have = 0;
    memcpy(s_wire + s_wire_n, "\x7f\xff\xff\xff" "abc", 7), s_wire_at = s_wire_n, s_wire_n += 7;
    CHECK(!listen());  // a length that can't be right

    // picking a speaker
    mdns_ip_addr_t a1 = {.addr.u_addr.ip4.addr = 0x0a01a8c0}, a2 = {.addr.u_addr.ip4.addr = 0x0b01a8c0};
    mdns_txt_item_t tv[] = {{"fn", "Living room TV"}, {"md", "Chromecast"}}, gh[] = {{"fn", "Kitchen speaker"}, {"md", "Google Home Mini"}};
    mdns_result_t r2 = {.txt = gh, .txt_count = 2, .port = 8009, .addr = &a2}, r1 = {.next = &r2, .txt = tv, .txt_count = 2, .port = 8009, .addr = &a1};
    s_found = &r1;
    CHECK(find() && !strcmp(s_ip, "192.168.1.11") && !strcmp(s_name, "Kitchen speaker"));
    strcpy(g_set.speaker, "living room tv");
    CHECK(find() && !strcmp(s_ip, "192.168.1.10"));
    strcpy(g_set.speaker, "kitchen");
    CHECK(!find());
    gh[0].value = "A\xD0\xA3\xD0\xBC\xD0\xBD\xD0\xB0\xD1\x8F \xD0\xBA\xD0\xBE\xD0\xBB\xD0\xBE\xD0\xBD\xD0\xBA\xD0\xB0 \xD0\xB2 \xD0\xB3\xD0\xBE\xD1\x81\xD1\x82\xD0\xB8\xD0\xBD\xD0\xBE\xD0\xB9";
    short_name(gh[0].value, g_set.speaker);      // too long to keep: what's kept still finds it, and ends with a whole letter
    CHECK(strlen(g_set.speaker) == 38 && (g_set.speaker[37] & 0xC0) == 0x80 && find() && !strcmp(s_ip, "192.168.1.11"));
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
