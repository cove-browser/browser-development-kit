/* A page's media session (bdk_contents_media_session and its family, swift-api.md 6.7): the JSON,
 * MEDIA_SESSION_CHANGED, the artwork, and the checks of perform and seek, which every runtime makes
 * (an unknown action, several, SEEK_TO through perform, a position that is not a finite one, an
 * action the session does not offer). What needs the page to play (bdk_harness_set_media_session)
 * is skipped by a runtime without the hook; the engine plays real media in
 * tests_engine_page_state.c. */
#include <math.h>
#include <stdlib.h>

#include "test_support.h"

#define URL_A "https://example.com/a"

static const char* kSession =
    "{\"title\":\"Song\",\"artist\":\"Band\",\"album\":\"Record\","
    "\"artwork\":[{\"url\":\"https://example.com/cover.png\",\"type\":\"image/png\","
    "\"sizes\":[{\"width\":512,\"height\":512}]}],\"playback\":\"playing\","
    "\"position\":{\"duration\":240,\"elapsed\":12.5,\"rate\":1,\"updatedAt\":1700000000000},"
    "\"hasVideo\":false,\"actions\":[\"play\",\"pause\",\"stop\",\"seekTo\"]}";

static const uint8_t kPng[] = {0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a};

static bdk_contents_t new_page(void) {
    t_start_frozen();
    bdk_contents_t c = t_new_contents(t_new_profile("Media"));
    bdk_error_t err = 0;
    REQUIRE(bdk_contents_load(c, S(URL_A), &err) == BDK_OK);
    t_pump();
    return c;
}

static void session_of(bdk_contents_t c, char* out, size_t n) {
    bdk_buffer_t b = 0;
    bdk_error_t err = 0;
    REQUIRE(bdk_contents_media_session(c, &b, &err) == BDK_OK);
    t_buffer_text(b, out, n);
}

static int has_hooks(bdk_contents_t c) {
    char log[8];
    return bdk_harness_media_requests(c, log, sizeof log) != BDK_ERR_INVALID_ARGUMENT;
}

static int last_kind(const t_events_t* ev, uint32_t kind) {
    int last = -1;
    for (int i = 0; i < ev->count; ++i) {
        if (ev->kind[i] == kind)
            last = i;
    }
    return last;
}

static void test_a_page_with_no_media_has_no_session(void) {
    bdk_contents_t c = new_page();
    char json[256];
    session_of(c, json, sizeof json);
    CHECK(strcmp(json, "null") == 0);
    bdk_buffer_t art = 0;
    bdk_error_t err = 0;
    REQUIRE(bdk_contents_media_artwork(c, &art, &err) == BDK_OK);
    CHECK(bdk_buffer_bytes(art).length == 0);
    bdk_release(art);
    CHECK(bdk_contents_media_perform(c, BDK_MEDIA_ACTION_PLAY, &err) == BDK_ERR_FAILED);
    CHECK(t_error_is(err, "contents", "commandDisabled"));
    err = 0;
    CHECK(bdk_contents_media_seek(c, 10, &err) == BDK_ERR_FAILED);
    CHECK(t_error_is(err, "contents", "commandDisabled"));
}

static void test_perform_and_seek_check_their_arguments(void) {
    bdk_contents_t c = new_page();
    bdk_error_t err = 0;
    CHECK(bdk_contents_media_perform(c, 0, &err) == BDK_ERR_INVALID_ARGUMENT);
    CHECK(bdk_contents_media_perform(c, BDK_MEDIA_ACTION_PLAY | BDK_MEDIA_ACTION_PAUSE, &err) ==
          BDK_ERR_INVALID_ARGUMENT);
    CHECK(bdk_contents_media_perform(c, BDK_MEDIA_ACTION_SEEK_TO, &err) ==
          BDK_ERR_INVALID_ARGUMENT);
    CHECK(bdk_contents_media_perform(c, 1u << 30, &err) == BDK_ERR_INVALID_ARGUMENT);
    CHECK(bdk_contents_media_seek(c, -1, &err) == BDK_ERR_INVALID_ARGUMENT);
    CHECK(bdk_contents_media_seek(c, NAN, &err) == BDK_ERR_INVALID_ARGUMENT);
    CHECK(bdk_contents_media_seek(c, INFINITY, &err) == BDK_ERR_INVALID_ARGUMENT);
    CHECK(bdk_contents_media_session(c, NULL, &err) == BDK_ERR_INVALID_ARGUMENT);
    CHECK(bdk_contents_media_artwork(c, NULL, &err) == BDK_ERR_INVALID_ARGUMENT);
    bdk_buffer_t b = 0;
    CHECK(bdk_contents_media_session(0, &b, &err) == BDK_ERR_STALE_HANDLE && b == 0);
    CHECK(bdk_contents_media_perform(0, BDK_MEDIA_ACTION_PLAY, &err) == BDK_ERR_STALE_HANDLE);
}

static void test_the_session_is_state_and_each_change_an_event(void) {
    bdk_contents_t c = new_page();
    if (!has_hooks(c))
        return;
    t_events_t ev;
    t_ev_init_all(&ev);
    REQUIRE(bdk_contents_subscribe(c, t_on_contents_event, &ev, t_on_event_release) != 0);
    REQUIRE(bdk_harness_set_media_session(c, kSession) == BDK_OK);
    char json[1024];
    session_of(c, json, sizeof json);
    CHECK(strcmp(json, kSession) == 0); /* the same JSON, member for member */
    t_pump();
    int changed = last_kind(&ev, BDK_CONTENTS_EVENT_MEDIA_SESSION_CHANGED);
    REQUIRE(changed >= 0);
    CHECK(strncmp(ev.detail[changed], "{\"title\":\"Song\"", 15) == 0);
    REQUIRE(bdk_harness_set_media_session(c, "null") == BDK_OK);
    session_of(c, json, sizeof json);
    CHECK(strcmp(json, "null") == 0);
    t_pump();
    changed = last_kind(&ev, BDK_CONTENTS_EVENT_MEDIA_SESSION_CHANGED);
    CHECK(strcmp(ev.detail[changed], "null") == 0);
}

static void test_live_media_has_no_duration_and_unknown_metadata_is_absent(void) {
    bdk_contents_t c = new_page();
    if (!has_hooks(c))
        return;
    REQUIRE(bdk_harness_set_media_session(
                c,
                "{\"playback\":\"paused\",\"position\":{\"duration\":null,\"elapsed\":3,"
                "\"rate\":1,\"updatedAt\":5},\"hasVideo\":true,\"actions\":[\"play\"]}") == BDK_OK);
    char json[512];
    session_of(c, json, sizeof json);
    CHECK(strcmp(json, "{\"artwork\":[],\"playback\":\"paused\",\"position\":{\"duration\":null,"
                       "\"elapsed\":3,\"rate\":1,\"updatedAt\":5},\"hasVideo\":true,"
                       "\"actions\":[\"play\"]}") == 0);
    CHECK(bdk_harness_set_media_session(c, "{\"playback\":\"loud\"}") == BDK_ERR_INVALID_ARGUMENT);
    CHECK(bdk_harness_set_media_session(c, "{\"playback\":\"playing\",\"actions\":[\"dance\"]}") ==
          BDK_ERR_INVALID_ARGUMENT);
    session_of(c, json, sizeof json);
    CHECK(strstr(json, "\"playback\":\"paused\"") != NULL); /* a refused one changes nothing */
}

static void test_the_application_controls_what_the_session_offers(void) {
    bdk_contents_t c = new_page();
    if (!has_hooks(c))
        return;
    REQUIRE(bdk_harness_set_media_session(c, kSession) == BDK_OK);
    bdk_error_t err = 0;
    CHECK(bdk_contents_media_perform(c, BDK_MEDIA_ACTION_PAUSE, &err) == BDK_OK);
    char json[1024];
    session_of(c, json, sizeof json);
    CHECK(strstr(json, "\"playback\":\"paused\"") != NULL);
    /* nextTrack is not offered: refused, and the page never hears of it. */
    CHECK(bdk_contents_media_perform(c, BDK_MEDIA_ACTION_NEXT_TRACK, &err) == BDK_ERR_FAILED);
    CHECK(t_error_is(err, "contents", "commandDisabled"));
    err = 0;
    CHECK(bdk_contents_media_seek(c, 42, &err) == BDK_OK);
    session_of(c, json, sizeof json);
    CHECK(strstr(json, "\"elapsed\":42") != NULL);
    CHECK(bdk_contents_media_perform(c, BDK_MEDIA_ACTION_STOP, &err) == BDK_OK);
    session_of(c, json, sizeof json);
    CHECK(strcmp(json, "null") == 0); /* stopping ends the session */
    char log[128];
    REQUIRE(bdk_harness_media_requests(c, log, sizeof log) == BDK_OK);
    CHECK(strcmp(log, "pause,seekTo:42,stop") == 0);
}

static void test_the_artwork_is_bdks_own_fetch(void) {
    bdk_contents_t c = new_page();
    if (!has_hooks(c))
        return;
    REQUIRE(bdk_harness_set_media_session(c, kSession) == BDK_OK);
    t_events_t ev;
    t_ev_init_all(&ev);
    REQUIRE(bdk_contents_subscribe(c, t_on_contents_event, &ev, t_on_event_release) != 0);
    REQUIRE(bdk_harness_set_media_artwork(c, kPng, sizeof kPng) == BDK_OK);
    bdk_buffer_t art = 0;
    bdk_error_t err = 0;
    REQUIRE(bdk_contents_media_artwork(c, &art, &err) == BDK_OK);
    bdk_bytes_t bytes = bdk_buffer_bytes(art);
    CHECK(bytes.length == sizeof kPng && memcmp(bytes.data, kPng, sizeof kPng) == 0);
    bdk_release(art);
    t_pump();
    CHECK(last_kind(&ev, BDK_CONTENTS_EVENT_MEDIA_SESSION_CHANGED) >= 0);
}

/* Picture-in-picture through the session: refused while the session does not offer it, then the
   page's state and event follow entering and leaving. */
static void test_picture_in_picture_is_the_sessions_to_offer(void) {
    bdk_contents_t c = new_page();
    bdk_error_t err = 0;
    CHECK(bdk_contents_enter_picture_in_picture(c, &err) == BDK_ERR_FAILED);
    CHECK(t_error_is(err, "contents", "commandDisabled"));
    err = 0;
    CHECK(bdk_contents_exit_picture_in_picture(c, &err) == BDK_OK); /* none open: nothing */
    CHECK(bdk_contents_enter_picture_in_picture(0, &err) == BDK_ERR_STALE_HANDLE);
    if (!has_hooks(c))
        return;
    REQUIRE(bdk_harness_set_media_session(c, kSession) == BDK_OK); /* audio only */
    CHECK(bdk_contents_enter_picture_in_picture(c, &err) == BDK_ERR_FAILED);
    CHECK(t_error_is(err, "contents", "commandDisabled"));
    err = 0;
    REQUIRE(bdk_harness_set_media_session(
                c, "{\"playback\":\"playing\",\"hasVideo\":true,"
                   "\"actions\":[\"pause\",\"enterPictureInPicture\",\"exitPictureInPicture\"]}") ==
            BDK_OK);
    t_events_t ev;
    t_ev_init_all(&ev);
    REQUIRE(bdk_contents_subscribe(c, t_on_contents_event, &ev, t_on_event_release) != 0);
    REQUIRE(bdk_contents_enter_picture_in_picture(c, &err) == BDK_OK);
    bdk_contents_state_t st;
    memset(&st, 0, sizeof st);
    st.struct_size = sizeof st;
    REQUIRE(bdk_contents_state(c, &st, &err) == BDK_OK);
    CHECK(st.picture_in_picture == 1);
    REQUIRE(bdk_contents_exit_picture_in_picture(c, &err) == BDK_OK);
    REQUIRE(bdk_contents_state(c, &st, &err) == BDK_OK);
    CHECK(st.picture_in_picture == 0);
    t_pump();
    int entered = last_kind(&ev, BDK_CONTENTS_EVENT_PICTURE_IN_PICTURE_CHANGED);
    REQUIRE(entered >= 0);
    CHECK(strcmp(ev.detail[entered], "{\"pictureInPicture\":false}") == 0);
    char log[128];
    REQUIRE(bdk_harness_media_requests(c, log, sizeof log) == BDK_OK);
    CHECK(strcmp(log, "enterPictureInPicture") == 0);
}

const t_test_t t_media_session_tests[] = {
    {"media.no_media_no_session", test_a_page_with_no_media_has_no_session},
    {"media.perform_and_seek_check_arguments", test_perform_and_seek_check_their_arguments},
    {"media.session_state_and_events", test_the_session_is_state_and_each_change_an_event},
    {"media.live_and_unknown_metadata",
     test_live_media_has_no_duration_and_unknown_metadata_is_absent},
    {"media.application_controls_offered_actions",
     test_the_application_controls_what_the_session_offers},
    {"media.artwork_is_bdks_fetch", test_the_artwork_is_bdks_own_fetch},
    {"media.picture_in_picture_is_the_sessions", test_picture_in_picture_is_the_sessions_to_offer},
    {NULL, NULL}};
