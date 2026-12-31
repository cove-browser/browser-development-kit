/* Engine scenarios for the page state of T-ABI-03's catch-up (bdk_contents.h): a real page's
   favicon reaches the state, the event and the profile's favicon database (favicons.get, which
   reads and never fetches), HTML fullscreen and the link under the pointer report their events,
   and a page playing audio with Media Session metadata has a media session the application reads
   and controls; a playing video enters picture-in-picture through it (fixtures/media/clip.webm,
   six seconds of VP8 and Opus). A page's theme color and document background reach the state
   and COLORS_CHANGED.
   The pages come from the loopback server, because the browser fetches the icon and the engine's
   interceptor serves navigations only. The rules every runtime follows are tests_page_state.c,
   which runs here too. Built only into the engine conformance app (BDK_HARNESS_ENGINE_TESTS). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bdk/bdk_broker.h"
#include "bdk_testing.h"
#include "engine_http_server.h"
#include "test_support.h"

void bdk_harness_engine_show(bdk_contents_t contents, int visible);

static const char kPage[] =
    "<html><head><title>page</title><link rel=\"icon\" href=\"/icon.png\"></head>"
    "<body style=\"margin:0\"><a id=\"link\" href=\"/linked.html\" style=\"display:block;"
    "width:200px;height:100px\">link</a></body></html>";

/* Plays the tone with Media Session metadata (the icon as artwork) and handlers for the next and
   previous track, which tell the title. */
static const char kMediaPage[] =
    "<html><head><title>media</title></head><body><audio id=\"a\" src=\"/tone.wav\" loop></audio>"
    "<script>navigator.mediaSession.metadata = new MediaMetadata({title: 'Tone', artist: 'BDK',"
    " album: 'Tests', artwork: [{src: '/icon.png', sizes: '192x192', type: 'image/png'}]});"
    "navigator.mediaSession.setActionHandler('nexttrack', () => document.title = 'next');"
    "navigator.mediaSession.setActionHandler('previoustrack', () => document.title = 'previous');"
    "</script></body></html>";

/* Eight seconds of a 440 Hz square wave, 8 kHz mono 8-bit PCM: long enough for Chromium to treat
   it as content with a session of its own (shorter media is transient). */
#define TONE_SAMPLES (8000 * 8)
static unsigned char g_tone[44 + TONE_SAMPLES];

static size_t make_tone(void) {
    unsigned char* w = g_tone;
    const unsigned data = TONE_SAMPLES, riff = 36 + TONE_SAMPLES;
    memcpy(w, "RIFF", 4);
    for (int i = 0; i < 4; ++i)
        w[4 + i] = (unsigned char)(riff >> (8 * i));
    memcpy(w + 8, "WAVEfmt ", 8);
    const unsigned char fmt[16] = {16, 0, 0, 0, 1, 0, 1, 0, 0x40, 0x1f, 0, 0, 0x40, 0x1f, 0, 0};
    memcpy(w + 16, fmt, 16);
    w[32] = 1; /* block align */
    w[33] = 0;
    w[34] = 8; /* bits per sample */
    w[35] = 0;
    memcpy(w + 36, "data", 4);
    for (int i = 0; i < 4; ++i)
        w[40 + i] = (unsigned char)(data >> (8 * i));
    for (unsigned i = 0; i < TONE_SAMPLES; ++i)
        w[44 + i] = (i / 9) % 2 ? 0xa0 : 0x60;
    return sizeof g_tone;
}

static const char kVideoPage[] =
    "<html><head><title>video</title></head><body>"
    "<video id=\"v\" src=\"/clip.webm\" loop width=\"96\" height=\"64\"></video></body></html>";

/* Declares a theme color and paints its document dark. */
static const char kColorsPage[] =
    "<html><head><title>colors</title><meta name=\"theme-color\" content=\"#336699\"></head>"
    "<body style=\"background:#202020\">colors</body></html>";

static unsigned char g_clip[65536];

/* The video fixture, read from beside this file; its length, 0 when it cannot be read. */
static size_t read_clip(void) {
    char path[1024];
    snprintf(path, sizeof path, "%s", __FILE__);
    char* slash = strrchr(path, '/');
    if (!slash)
        return 0;
    snprintf(slash, sizeof path - (size_t)(slash - path), "/fixtures/media/clip.webm");
    FILE* f = fopen(path, "rb");
    if (!f)
        return 0;
    const size_t n = fread(g_clip, 1, sizeof g_clip, f);
    fclose(f);
    return n;
}

static int start_server(void) {
    unsigned char icon[1024];
    const size_t icon_length = t_http_test_icon(icon, sizeof icon);
    const t_http_route_t routes[] = {
        {"/page.html", "text/html", kPage, sizeof kPage - 1, NULL},
        {"/icon.png", "image/png", icon, icon_length, NULL},
        {"/media.html", "text/html", kMediaPage, sizeof kMediaPage - 1, NULL},
        {"/tone.wav", "audio/wav", g_tone, make_tone(), NULL},
        {"/video.html", "text/html", kVideoPage, sizeof kVideoPage - 1, NULL},
        {"/clip.webm", "video/webm", g_clip, read_clip(), NULL},
        {"/colors.html", "text/html", kColorsPage, sizeof kColorsPage - 1, NULL},
    };
    return t_http_start(routes, 7);
}

static bdk_profile_t g_profile;

static int wait_for_title(bdk_contents_t c, const char* want);
static t_events_t g_ev;

static void settle(double seconds) {
    for (int i = 0; i < (int)(seconds / 0.05); ++i) {
        t_pump();
        bdk_testing_run_for(0.05);
    }
}

/* Pumps until an event of `kind` whose detail contains `needle` (NULL: any) arrived. */
static int wait_for_event(uint32_t kind, const char* needle) {
    for (int i = 0; i < 300; ++i) {
        for (int k = 0; k < g_ev.count; ++k) {
            if (g_ev.kind[k] == kind && (!needle || strstr(g_ev.detail[k], needle)))
                return k;
        }
        t_pump();
        bdk_testing_run_for(0.05);
    }
    printf("    no event %u with \"%s\"\n", kind, needle ? needle : "");
    return -1;
}

/* One page of g_profile that loaded `path` of the server, shown in a window. */
static bdk_contents_t open_at(const char* path) {
    bdk_contents_t c = t_new_contents(g_profile);
    t_ev_init_all(&g_ev);
    REQUIRE(bdk_contents_subscribe(c, t_on_contents_event, &g_ev, t_on_event_release) != 0);
    bdk_harness_engine_show(c, 1);
    bdk_error_t err = 0;
    REQUIRE(bdk_contents_load(c, S(t_http_url(path)), &err) == BDK_OK);
    REQUIRE(wait_for_event(BDK_CONTENTS_EVENT_LOAD_FINISHED, NULL) >= 0);
    return c;
}

/* The same, with a runtime and a profile of its own. */
static bdk_contents_t start_at(const char* path) {
    t_start_frozen();
    g_profile = t_new_profile("PageState");
    return open_at(path);
}

static bdk_contents_t start(void) {
    return start_at("/page.html");
}

static void finish(bdk_contents_t c) {
    bdk_harness_engine_show(c, 0);
    settle(0.5);
    t_http_stop();
}

static void state_of(bdk_contents_t c, bdk_contents_state_t* st) {
    memset(st, 0, sizeof *st);
    st->struct_size = sizeof *st;
    bdk_error_t err = 0;
    REQUIRE(bdk_contents_state(c, st, &err) == BDK_OK);
}

static void favicons_get(const char* page_url, t_capture_t* cap) {
    char args[256];
    snprintf(args, sizeof args, "{\"url\":\"%s\",\"size\":32}", page_url);
    bdk_invoke_options_t o;
    memset(&o, 0, sizeof o);
    o.struct_size = sizeof o;
    o.profile = g_profile;
    t_cap_init(cap);
    REQUIRE(bdk_invoke_named(t_runtime, S("favicons.get"), S(args), &o, t_on_result, NULL, cap,
                             t_on_release) != 0);
    for (int i = 0; i < 100 && cap->results == 0; ++i) {
        t_pump();
        bdk_testing_run_for(0.05);
    }
    REQUIRE(cap->results == 1);
}

/* The page's favicon is a PNG of 32 pixels: the largest bitmap, not the 1x one of 16. */
static void check_favicon_is_the_largest(bdk_contents_t c) {
    bdk_buffer_t png = 0;
    bdk_error_t err = 0;
    REQUIRE(bdk_contents_favicon(c, &png, &err) == BDK_OK);
    bdk_bytes_t bytes = bdk_buffer_bytes(png);
    REQUIRE(bytes.length > 24 && memcmp(bytes.data, "\x89PNG", 4) == 0);
    /* The width, big-endian, opens the IHDR chunk. */
    CHECK(memcmp(bytes.data + 16, "\0\0\0\x20", 4) == 0);
    bdk_release(png);
}

/* The page's <link rel=icon> loads: FAVICON_CHANGED names it, the state has its URL and the
   image is its largest bitmap; the profile's database then answers favicons.get for the page's URL.
 */
static void test_engine_a_page_favicon_reaches_state_event_and_database(void) {
    if (!start_server()) {
        printf("    skipped: no loopback socket\n");
        return;
    }
    bdk_contents_t c = start();
    const char* icon = t_http_url("/icon.png");
    char want[160];
    snprintf(want, sizeof want, "\"url\":\"%s\"", icon);
    CHECK(wait_for_event(BDK_CONTENTS_EVENT_FAVICON_CHANGED, want) >= 0);
    bdk_contents_state_t st;
    state_of(c, &st);
    CHECK(str_is(st.favicon_url, icon));
    check_favicon_is_the_largest(c);
    /* The database is written on its own sequence: wait for it. */
    const char* page = t_http_url("/page.html");
    char page_url[160];
    snprintf(page_url, sizeof page_url, "%s", page);
    t_capture_t cap;
    int stored = 0;
    for (int i = 0; i < 40 && !stored; ++i) {
        favicons_get(page_url, &cap);
        stored = !cap.has_error && strstr(cap.json, "\"data\":\"iVBORw0KGgo") != NULL;
        if (!stored)
            settle(0.25);
    }
    CHECK(stored);
    CHECK(strstr(cap.json, want) != NULL);
    /* A URL with nothing stored is null: nothing is fetched for the caller. */
    favicons_get("https://never-visited.test/", &cap);
    CHECK(strcmp(cap.json, "{\"icon\":null}") == 0);
    finish(c);
}

/* A private profile's database keeps no icon, so the page's own is the only one there is. */
static void test_engine_a_private_page_has_its_largest_favicon(void) {
    if (!start_server()) {
        printf("    skipped: no loopback socket\n");
        return;
    }
    t_start_frozen();
    bdk_error_t err = 0;
    REQUIRE(bdk_profile_open_private(t_runtime, &g_profile, &err) == BDK_OK);
    bdk_contents_t c = open_at("/page.html");
    CHECK(wait_for_event(BDK_CONTENTS_EVENT_FAVICON_CHANGED, "/icon.png") >= 0);
    check_favicon_is_the_largest(c);
    t_capture_t cap;
    favicons_get(t_http_url("/page.html"), &cap);
    CHECK(strcmp(cap.json, "{\"icon\":null}") == 0);
    finish(c);
}

/* HTML fullscreen through the default presenter reports entering and leaving. Like
   engine_ui_fullscreen_with_no_handler_uses_the_default_presenter, it needs an unlocked screen:
   with it locked the window never becomes fullscreen, so the page never enters. */
static void test_engine_html_fullscreen_reports_its_changes(void) {
    if (!start_server()) {
        printf("    skipped: no loopback socket\n");
        return;
    }
    bdk_contents_t c = start();
    t_ev_init_all(&g_ev); /* the load's events are not this scenario's */
    REQUIRE(bdk_contents_focus(c) == BDK_OK);
    /* The page's own fullscreenchange names the moment it is in, before it may leave. */
    REQUIRE(bdk_testing_execute_script(
                c,
                S("document.onfullscreenchange=()=>{document.title=document.fullscreenElement?"
                  "'in':'out'};document.documentElement.requestFullscreen()"),
                1) == BDK_OK);
    CHECK(wait_for_event(BDK_CONTENTS_EVENT_FULLSCREEN_CHANGED, "true") >= 0);
    CHECK(wait_for_title(c, "in"));
    bdk_contents_state_t st;
    state_of(c, &st);
    CHECK(st.fullscreen == 1);
    REQUIRE(bdk_testing_execute_script(c, S("document.exitFullscreen()"), 1) == BDK_OK);
    CHECK(wait_for_title(c, "out"));
    CHECK(wait_for_event(BDK_CONTENTS_EVENT_FULLSCREEN_CHANGED, "false") >= 0);
    state_of(c, &st);
    CHECK(st.fullscreen == 0);
    finish(c);
}

/* Moves the pointer to x, y in the page's view, again every quarter second (a page that has not
   drawn its first frame drops input), until a HOVERED_LINK_CHANGED from index `from` on names
   `link` ("" for none). Its index, or -1. */
static int hover_until(bdk_contents_t c, int x, int y, const char* link, int from) {
    char args[128];
    char out[64];
    snprintf(args, sizeof args, "{\"contents\":\"%llu\",\"x\":%d,\"y\":%d}", (unsigned long long)c,
             x, y);
    for (int i = 0; i < 300; ++i) {
        if (i % 5 == 0)
            REQUIRE(bdk_testing_command(t_runtime, S("input.mouseMove"), S(args), out,
                                        sizeof out) == BDK_OK);
        for (int k = from; k < g_ev.count; ++k) {
            if (g_ev.kind[k] == BDK_CONTENTS_EVENT_HOVERED_LINK_CHANGED &&
                strcmp(g_ev.url[k], link) == 0)
                return k;
        }
        t_pump();
        bdk_testing_run_for(0.05);
    }
    printf("    no hovered link \"%s\"\n", link);
    return -1;
}

/* The pointer over the page's link names it; leaving the link reports none. */
static void test_engine_the_link_under_the_pointer_is_reported(void) {
    if (!start_server()) {
        printf("    skipped: no loopback socket\n");
        return;
    }
    bdk_contents_t c = start();
    t_ev_init_all(&g_ev); /* the load's events are not this scenario's */
    char linked[160];
    snprintf(linked, sizeof linked, "%s", t_http_url("/linked.html"));
    const int over = hover_until(c, 50, 50, linked, 0);
    CHECK(over >= 0);
    CHECK(hover_until(c, 400, 400, "", over + 1) > over);
    finish(c);
}

static void session_json(bdk_contents_t c, char* out, size_t n) {
    bdk_buffer_t b = 0;
    bdk_error_t err = 0;
    REQUIRE(bdk_contents_media_session(c, &b, &err) == BDK_OK);
    t_buffer_text(b, out, n);
}

/* Pumps until the session's JSON contains every one of `needles` (NULL-terminated). */
static int wait_for_session(bdk_contents_t c, const char* const* needles, char* json, size_t n) {
    for (int i = 0; i < 300; ++i) {
        session_json(c, json, n);
        int all = 1;
        for (const char* const* k = needles; *k; ++k)
            all = all && strstr(json, *k) != NULL;
        if (all)
            return 1;
        t_pump();
        bdk_testing_run_for(0.05);
    }
    printf("    the session is %s\n", json);
    return 0;
}

static int wait_for_title(bdk_contents_t c, const char* want) {
    for (int i = 0; i < 300; ++i) {
        bdk_contents_state_t st;
        state_of(c, &st);
        if (str_is(st.title, want))
            return 1;
        t_pump();
        bdk_testing_run_for(0.05);
    }
    printf("    the title is not \"%s\"\n", want);
    return 0;
}

/* The page plays: its session has the page's metadata and handlers, it is audible, BDK fetches
   the artwork, and pause and the next track reach the page. */
static void test_engine_a_playing_page_has_a_session_the_application_controls(void) {
    if (!start_server()) {
        printf("    skipped: no loopback socket\n");
        return;
    }
    bdk_contents_t c = start_at("/media.html");
    char json[2048];
    session_json(c, json, sizeof json);
    CHECK(strcmp(json, "null") == 0); /* nothing plays yet */
    REQUIRE(bdk_testing_execute_script(c, S("document.getElementById('a').play()"), 1) == BDK_OK);
    const char* playing[] = {"\"title\":\"Tone\"",
                             "\"artist\":\"BDK\"",
                             "\"album\":\"Tests\"",
                             "\"playback\":\"playing\"",
                             "\"nextTrack\"",
                             "\"previousTrack\"",
                             "\"pause\"",
                             "/icon.png",
                             NULL};
    CHECK(wait_for_session(c, playing, json, sizeof json));
    CHECK(strstr(json, "\"hasVideo\":false") != NULL);
    CHECK(wait_for_event(BDK_CONTENTS_EVENT_MEDIA_SESSION_CHANGED, "Tone") >= 0);
    CHECK(wait_for_event(BDK_CONTENTS_EVENT_AUDIO_CHANGED, "\"audio\":1") >= 0);
    /* The artwork, fetched by BDK through the page. */
    int fetched = 0;
    for (int i = 0; i < 200 && !fetched; ++i) {
        bdk_buffer_t art = 0;
        bdk_error_t err = 0;
        REQUIRE(bdk_contents_media_artwork(c, &art, &err) == BDK_OK);
        bdk_bytes_t bytes = bdk_buffer_bytes(art);
        fetched = bytes.length > 8 && memcmp(bytes.data, "\x89PNG", 4) == 0;
        bdk_release(art);
        if (!fetched) {
            t_pump();
            bdk_testing_run_for(0.05);
        }
    }
    CHECK(fetched);
    bdk_error_t err = 0;
    REQUIRE(bdk_contents_media_perform(c, BDK_MEDIA_ACTION_NEXT_TRACK, &err) == BDK_OK);
    CHECK(wait_for_title(c, "next"));
    /* Muted, it still plays: Chromium takes its players out of the session, and the page keeps
       its session, with nothing to ask of it until it is unmuted. */
    REQUIRE(bdk_contents_set_muted(c, 1, &err) == BDK_OK);
    const char* muted[] = {"\"title\":\"Tone\"", "\"playback\":\"playing\"", "\"actions\":[]",
                           NULL};
    CHECK(wait_for_session(c, muted, json, sizeof json));
    settle(1.0);
    session_json(c, json, sizeof json);
    CHECK(strstr(json, "\"title\":\"Tone\"") != NULL); /* it stays */
    REQUIRE(bdk_contents_set_muted(c, 0, &err) == BDK_OK);
    const char* unmuted[] = {"\"title\":\"Tone\"", "\"pause\"", NULL};
    CHECK(wait_for_session(c, unmuted, json, sizeof json));
    REQUIRE(bdk_contents_media_perform(c, BDK_MEDIA_ACTION_PAUSE, &err) == BDK_OK);
    const char* paused[] = {"\"playback\":\"paused\"", NULL};
    CHECK(wait_for_session(c, paused, json, sizeof json));
    /* The page offers no ad to skip. */
    CHECK(bdk_contents_media_perform(c, BDK_MEDIA_ACTION_SKIP_AD, &err) == BDK_ERR_FAILED);
    CHECK(t_error_is(err, "contents", "commandDisabled"));
    finish(c);
}

/* A playing video: its session offers picture-in-picture, which the application opens and closes;
   the page's state and events follow the window. The window is a real one in front of everything,
   so a silent run skips it. */
static void test_engine_a_playing_video_enters_picture_in_picture(void) {
    if (getenv("BDK_ENGINE_SILENT")) {
        printf("    skipped: a picture-in-picture window would come to the front\n");
        return;
    }
    if (!start_server()) {
        printf("    skipped: no loopback socket\n");
        return;
    }
    bdk_contents_t c = start_at("/video.html");
    bdk_error_t err = 0;
    CHECK(bdk_contents_enter_picture_in_picture(c, &err) == BDK_ERR_FAILED); /* nothing plays */
    CHECK(t_error_is(err, "contents", "commandDisabled"));
    err = 0;
    REQUIRE(bdk_testing_execute_script(c, S("document.getElementById('v').play()"), 1) == BDK_OK);
    char json[2048];
    const char* offered[] = {"\"hasVideo\":true", "\"enterPictureInPicture\"", NULL};
    REQUIRE(wait_for_session(c, offered, json, sizeof json));
    t_ev_init_all(&g_ev);
    REQUIRE(bdk_contents_enter_picture_in_picture(c, &err) == BDK_OK);
    CHECK(wait_for_event(BDK_CONTENTS_EVENT_PICTURE_IN_PICTURE_CHANGED, "true") >= 0);
    bdk_contents_state_t st;
    state_of(c, &st);
    CHECK(st.picture_in_picture == 1);
    REQUIRE(bdk_contents_exit_picture_in_picture(c, &err) == BDK_OK);
    CHECK(wait_for_event(BDK_CONTENTS_EVENT_PICTURE_IN_PICTURE_CHANGED, "false") >= 0);
    state_of(c, &st);
    CHECK(st.picture_in_picture == 0);
    finish(c);
}

/* The page's <meta name=theme-color> and its body's background reach the state, with
   COLORS_CHANGED reporting them. */
static void test_engine_a_page_reports_its_colors(void) {
    if (!start_server()) {
        printf("    skipped: no loopback socket\n");
        return;
    }
    bdk_contents_t c = start_at("/colors.html");
    CHECK(wait_for_event(BDK_CONTENTS_EVENT_COLORS_CHANGED, "\"themeColor\":\"#336699ff\"") >= 0);
    CHECK(wait_for_event(BDK_CONTENTS_EVENT_COLORS_CHANGED, "\"backgroundColor\":\"#202020ff\"") >=
          0);
    bdk_contents_state_t st;
    state_of(c, &st);
    CHECK(st.theme_color == 0xFF336699U);
    CHECK(st.background_color == 0xFF202020U);
    finish(c);
}

const t_test_t t_engine_page_state_tests[] = {
    {"engine.pagestate.favicon_state_event_and_database",
     test_engine_a_page_favicon_reaches_state_event_and_database},
    {"engine.pagestate.private_favicon", test_engine_a_private_page_has_its_largest_favicon},
    {"engine.pagestate.html_fullscreen_events", test_engine_html_fullscreen_reports_its_changes},
    {"engine.pagestate.hovered_link_events", test_engine_the_link_under_the_pointer_is_reported},
    {"engine.pagestate.media_session_of_a_playing_page",
     test_engine_a_playing_page_has_a_session_the_application_controls},
    {"engine.pagestate.video_enters_picture_in_picture",
     test_engine_a_playing_video_enters_picture_in_picture},
    {"engine.pagestate.page_colors", test_engine_a_page_reports_its_colors},
    {NULL, NULL}};
