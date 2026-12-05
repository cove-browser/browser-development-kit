/* Page state of swift-api.md 6.2 that bdk_contents_state carries since T-ABI-03's catch-up: the
 * display URL, the favicon, audio, fullscreen, picture-in-picture and the page's colors, each with
 * its event, the hovered link, and favicons.get. The rules every runtime follows (the display URL
 * of an application's navigation, the struct size, the argument checks) run everywhere; what needs
 * a page to act (bdk_harness_set_page_state, bdk_harness_set_favicon) is skipped by a runtime
 * without the hooks, and the engine runs it on real pages (tests_engine_page_state.c). */
#include <stddef.h>
#include <stdlib.h>

#include "test_support.h"

#define URL_A "https://example.com/a"
#define URL_B "https://example.com/b"
#define ICON_A "https://example.com/a.ico"

/* The smallest PNG: one transparent pixel. */
static const uint8_t kPng[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48,
    0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00,
    0x00, 0x1f, 0x15, 0xc4, 0x89, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x44, 0x41, 0x54, 0x78,
    0x9c, 0x63, 0x00, 0x01, 0x00, 0x00, 0x05, 0x00, 0x01, 0x0d, 0x0a, 0x2d, 0xb4, 0x00,
    0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};

static bdk_profile_t g_profile;

static bdk_contents_t new_page(void) {
    t_start_frozen();
    g_profile = t_new_profile("State");
    return t_new_contents(g_profile);
}

static void watch_all(bdk_contents_t c, t_events_t* ev) {
    t_ev_init_all(ev);
    REQUIRE(bdk_contents_subscribe(c, t_on_contents_event, ev, t_on_event_release) != 0);
}

static void state_of(bdk_contents_t c, bdk_contents_state_t* st) {
    bdk_error_t err = 0;
    memset(st, 0, sizeof *st);
    st->struct_size = sizeof *st;
    REQUIRE(bdk_contents_state(c, st, &err) == BDK_OK);
}

static void load(bdk_contents_t c, const char* url) {
    bdk_error_t err = 0;
    REQUIRE(bdk_contents_load(c, S(url), &err) == BDK_OK);
}

/* The index of the first event of `kind` from `from` on, or -1. */
static int find_kind(const t_events_t* ev, uint32_t kind, int from) {
    for (int i = from; i < ev->count; ++i) {
        if (ev->kind[i] == kind)
            return i;
    }
    return -1;
}

static int count_kind(const t_events_t* ev, uint32_t kind) {
    int n = 0;
    for (int i = 0; i < ev->count; ++i)
        n += ev->kind[i] == kind;
    return n;
}

/* Whether the runtime has the page hooks; the tests that act as the page return early without. */
static int has_page_hooks(bdk_contents_t c) {
    return bdk_harness_set_page_state(c, "{}") != BDK_ERR_INVALID_ARGUMENT;
}

/* ---- the display URL ---- */

static void test_new_page_shows_about_blank_with_no_favicon(void) {
    bdk_contents_t c = new_page();
    bdk_contents_state_t st;
    state_of(c, &st);
    CHECK(str_is(st.display_url, "about:blank"));
    CHECK(st.favicon_url.length == 0);
    CHECK(st.fullscreen == 0 && st.picture_in_picture == 0);
    CHECK((st.audio & BDK_AUDIO_AUDIBLE) == 0);
}

static void test_a_new_page_has_no_theme_color(void) {
    bdk_contents_t c = new_page();
    bdk_contents_state_t st;
    state_of(c, &st);
    CHECK(st.theme_color == 0);
}

static void test_an_application_navigation_shows_its_url_before_it_commits(void) {
    bdk_contents_t c = new_page();
    t_events_t ev;
    watch_all(c, &ev);
    load(c, URL_A);
    bdk_contents_state_t st;
    state_of(c, &st);
    CHECK(str_is(st.url, "about:blank"));
    CHECK(str_is(st.display_url, URL_A)); /* the pending URL, at once */
    t_pump();
    state_of(c, &st);
    CHECK(str_is(st.url, URL_A) && str_is(st.display_url, URL_A));
    /* One change for the pending URL, one when the url follows at the commit. */
    int pending = find_kind(&ev, BDK_CONTENTS_EVENT_URL_CHANGED, 0);
    REQUIRE(pending >= 0);
    CHECK(str_has(S(ev.detail[pending]), "\"displayUrl\":\"" URL_A "\""));
    CHECK(str_has(S(ev.detail[pending]), "\"url\":\"about:blank\""));
    int committed = find_kind(&ev, BDK_CONTENTS_EVENT_URL_CHANGED, pending + 1);
    REQUIRE(committed > pending);
    CHECK(strcmp(ev.url[committed], URL_A) == 0);
    CHECK(find_kind(&ev, BDK_CONTENTS_EVENT_NAVIGATION_COMMITTED, 0) < committed);
    CHECK(count_kind(&ev, BDK_CONTENTS_EVENT_URL_CHANGED) == 2);
}

static void test_a_stopped_navigation_shows_the_committed_url_again(void) {
    bdk_contents_t c = new_page();
    load(c, URL_A);
    t_pump();
    t_events_t ev;
    watch_all(c, &ev);
    load(c, URL_B);
    bdk_error_t err = 0;
    REQUIRE(bdk_contents_stop(c, &err) == BDK_OK);
    bdk_contents_state_t st;
    state_of(c, &st);
    CHECK(str_is(st.display_url, URL_A));
    t_pump();
    state_of(c, &st);
    CHECK(str_is(st.url, URL_A) && str_is(st.display_url, URL_A));
    /* The pending URL was reported, then the committed one again: what was reported last agrees
       with the state. */
    int last = -1;
    for (int i = find_kind(&ev, BDK_CONTENTS_EVENT_URL_CHANGED, 0); i >= 0;
         i = find_kind(&ev, BDK_CONTENTS_EVENT_URL_CHANGED, i + 1))
        last = i;
    REQUIRE(last >= 0);
    CHECK(str_has(S(ev.detail[last]), "\"displayUrl\":\"" URL_A "\""));
}

static void test_a_reload_does_not_change_the_url(void) {
    bdk_contents_t c = new_page();
    load(c, URL_A);
    t_pump();
    t_events_t ev;
    watch_all(c, &ev);
    bdk_error_t err = 0;
    REQUIRE(bdk_contents_reload(c, 0, &err) == BDK_OK);
    t_pump();
    CHECK(find_kind(&ev, BDK_CONTENTS_EVENT_LOAD_FINISHED, 0) >= 0);
    CHECK(count_kind(&ev, BDK_CONTENTS_EVENT_URL_CHANGED) == 0);
}

static void test_a_caller_built_before_the_new_fields_reads_none_of_them(void) {
    bdk_contents_t c = new_page();
    load(c, URL_A);
    t_pump();
    bdk_contents_state_t st;
    memset(&st, 0xab, sizeof st);
    st.struct_size = offsetof(bdk_contents_state_t, display_url);
    bdk_error_t err = 0;
    REQUIRE(bdk_contents_state(c, &st, &err) == BDK_OK);
    CHECK(str_is(st.url, URL_A));
    const unsigned char* tail = (const unsigned char*)&st.display_url;
    for (size_t i = 0; i < sizeof st - offsetof(bdk_contents_state_t, display_url); ++i)
        CHECK(tail[i] == 0xab);
}

/* ---- audio, fullscreen, picture-in-picture, hovered link ---- */

static void test_muting_reports_an_audio_change(void) {
    bdk_contents_t c = new_page();
    t_events_t ev;
    watch_all(c, &ev);
    bdk_error_t err = 0;
    REQUIRE(bdk_contents_set_muted(c, 1, &err) == BDK_OK);
    REQUIRE(bdk_contents_set_muted(c, 1, &err) == BDK_OK); /* no change, no event */
    t_pump();
    int i = find_kind(&ev, BDK_CONTENTS_EVENT_AUDIO_CHANGED, 0);
    REQUIRE(i >= 0);
    CHECK(strcmp(ev.detail[i], "{\"audio\":2}") == 0);
    CHECK(count_kind(&ev, BDK_CONTENTS_EVENT_AUDIO_CHANGED) == 1);
}

static void test_page_state_changes_report_their_events(void) {
    bdk_contents_t c = new_page();
    if (!has_page_hooks(c))
        return;
    t_events_t ev;
    watch_all(c, &ev);
    REQUIRE(bdk_harness_set_page_state(c, "{\"audible\":true,\"fullscreen\":true}") == BDK_OK);
    REQUIRE(bdk_harness_set_page_state(c, "{\"pictureInPicture\":true}") == BDK_OK);
    REQUIRE(bdk_harness_set_page_state(c, "{\"audible\":true}") == BDK_OK); /* no change */
    bdk_contents_state_t st;
    state_of(c, &st);
    CHECK((st.audio & BDK_AUDIO_AUDIBLE) != 0);
    CHECK(st.fullscreen == 1 && st.picture_in_picture == 1);
    t_pump();
    int audio = find_kind(&ev, BDK_CONTENTS_EVENT_AUDIO_CHANGED, 0);
    REQUIRE(audio >= 0);
    CHECK(strcmp(ev.detail[audio], "{\"audio\":1}") == 0);
    CHECK(count_kind(&ev, BDK_CONTENTS_EVENT_AUDIO_CHANGED) == 1);
    int full = find_kind(&ev, BDK_CONTENTS_EVENT_FULLSCREEN_CHANGED, 0);
    REQUIRE(full >= 0);
    CHECK(strcmp(ev.detail[full], "{\"fullscreen\":true}") == 0);
    int pip = find_kind(&ev, BDK_CONTENTS_EVENT_PICTURE_IN_PICTURE_CHANGED, 0);
    REQUIRE(pip >= 0);
    CHECK(strcmp(ev.detail[pip], "{\"pictureInPicture\":true}") == 0);
    REQUIRE(bdk_harness_set_page_state(c, "{\"fullscreen\":false}") == BDK_OK);
    state_of(c, &st);
    CHECK(st.fullscreen == 0);
}

static void test_the_page_colors_are_state_with_one_event(void) {
    bdk_contents_t c = new_page();
    if (!has_page_hooks(c))
        return;
    t_events_t ev;
    watch_all(c, &ev);
    REQUIRE(bdk_harness_set_page_state(
                c, "{\"themeColor\":\"#336699\",\"backgroundColor\":\"#ffffff80\"}") == BDK_OK);
    REQUIRE(bdk_harness_set_page_state(c, "{\"themeColor\":\"#336699\"}") == BDK_OK); /* same */
    bdk_contents_state_t st;
    state_of(c, &st);
    CHECK(st.theme_color == 0xFF336699U);
    CHECK(st.background_color == 0x80FFFFFFU);
    REQUIRE(bdk_harness_set_page_state(c, "{\"themeColor\":null}") == BDK_OK);
    state_of(c, &st);
    CHECK(st.theme_color == 0 && st.background_color == 0x80FFFFFFU);
    t_pump();
    CHECK(count_kind(&ev, BDK_CONTENTS_EVENT_COLORS_CHANGED) == 2);
    int set = find_kind(&ev, BDK_CONTENTS_EVENT_COLORS_CHANGED, 0);
    REQUIRE(set >= 0);
    CHECK(strcmp(ev.detail[set],
                 "{\"themeColor\":\"#336699ff\",\"backgroundColor\":\"#ffffff80\"}") == 0);
    int cleared = find_kind(&ev, BDK_CONTENTS_EVENT_COLORS_CHANGED, set + 1);
    REQUIRE(cleared > set);
    CHECK(strcmp(ev.detail[cleared], "{\"themeColor\":null,\"backgroundColor\":\"#ffffff80\"}") ==
          0);
}

static void test_the_hovered_link_is_an_event(void) {
    bdk_contents_t c = new_page();
    if (!has_page_hooks(c))
        return;
    t_events_t ev;
    watch_all(c, &ev);
    REQUIRE(bdk_harness_set_page_state(c, "{\"hoveredLink\":\"" URL_B "\"}") == BDK_OK);
    REQUIRE(bdk_harness_set_page_state(c, "{\"hoveredLink\":null}") == BDK_OK);
    t_pump();
    int over = find_kind(&ev, BDK_CONTENTS_EVENT_HOVERED_LINK_CHANGED, 0);
    REQUIRE(over >= 0);
    CHECK(strcmp(ev.url[over], URL_B) == 0);
    int left = find_kind(&ev, BDK_CONTENTS_EVENT_HOVERED_LINK_CHANGED, over + 1);
    REQUIRE(left > over);
    CHECK(ev.url[left][0] == '\0');
}

static void test_the_page_hook_refuses_what_it_does_not_know(void) {
    bdk_contents_t c = new_page();
    if (!has_page_hooks(c))
        return;
    CHECK(bdk_harness_set_page_state(c, "{\"audible\":1}") == BDK_ERR_INVALID_ARGUMENT);
    CHECK(bdk_harness_set_page_state(c, "{\"volume\":true}") == BDK_ERR_INVALID_ARGUMENT);
    CHECK(bdk_harness_set_page_state(c, "[true]") == BDK_ERR_INVALID_ARGUMENT);
    CHECK(bdk_harness_set_page_state(c, "{\"themeColor\":\"#3366\"}") == BDK_ERR_INVALID_ARGUMENT);
    CHECK(bdk_harness_set_page_state(c, "{\"themeColor\":\"red\"}") == BDK_ERR_INVALID_ARGUMENT);
    CHECK(bdk_harness_set_page_state(c, "{\"backgroundColor\":1}") == BDK_ERR_INVALID_ARGUMENT);
    CHECK(bdk_harness_set_page_state(c, "{\"audible\":true,\"x\":1}") == BDK_ERR_INVALID_ARGUMENT);
    bdk_contents_state_t st;
    state_of(c, &st);
    CHECK((st.audio & BDK_AUDIO_AUDIBLE) == 0); /* a refused call changes nothing */
}

/* The default filter leaves the page-state kinds out: a navigation's own events are what the
   other tests count. */
static void test_the_default_recorder_counts_only_navigation_events(void) {
    bdk_contents_t c = new_page();
    t_events_t ev;
    t_ev_init(&ev);
    REQUIRE(bdk_contents_subscribe(c, t_on_contents_event, &ev, t_on_event_release) != 0);
    load(c, URL_A);
    t_pump();
    CHECK(count_kind(&ev, BDK_CONTENTS_EVENT_URL_CHANGED) == 0);
    CHECK(find_kind(&ev, BDK_CONTENTS_EVENT_NAVIGATION_COMMITTED, 0) >= 0);
}

/* ---- the favicon ---- */

static void favicon_of(bdk_contents_t c, uint8_t* out, size_t cap, size_t* length) {
    bdk_buffer_t b = 0;
    bdk_error_t err = 0;
    REQUIRE(bdk_contents_favicon(c, &b, &err) == BDK_OK);
    REQUIRE(b != 0);
    bdk_bytes_t v = bdk_buffer_bytes(b);
    *length = v.length;
    if (v.length && v.length <= cap)
        memcpy(out, v.data, v.length);
    bdk_release(b);
}

static void test_a_page_has_no_favicon_until_it_declares_one(void) {
    bdk_contents_t c = new_page();
    uint8_t bytes[128];
    size_t n = 1;
    favicon_of(c, bytes, sizeof bytes, &n);
    CHECK(n == 0);
    bdk_buffer_t b = 0;
    bdk_error_t err = 0;
    CHECK(bdk_contents_favicon(c, NULL, &err) == BDK_ERR_INVALID_ARGUMENT);
    CHECK(bdk_contents_favicon(0, &b, &err) == BDK_ERR_STALE_HANDLE && b == 0);
}

static void test_the_favicon_is_state_with_an_event_and_goes_with_the_document(void) {
    bdk_contents_t c = new_page();
    load(c, URL_A);
    t_pump();
    if (bdk_harness_set_favicon(c, ICON_A, kPng, sizeof kPng) == BDK_ERR_INVALID_ARGUMENT)
        return;
    t_events_t ev;
    watch_all(c, &ev);
    bdk_contents_state_t st;
    state_of(c, &st);
    CHECK(str_is(st.favicon_url, ICON_A));
    uint8_t bytes[128];
    size_t n = 0;
    favicon_of(c, bytes, sizeof bytes, &n);
    CHECK(n == sizeof kPng && memcmp(bytes, kPng, n) == 0);
    t_pump();
    int set = find_kind(&ev, BDK_CONTENTS_EVENT_FAVICON_CHANGED, 0);
    REQUIRE(set >= 0);
    CHECK(strcmp(ev.detail[set], "{\"url\":\"" ICON_A "\"}") == 0);
    /* The next document has none until it declares one. */
    load(c, URL_B);
    t_pump();
    state_of(c, &st);
    CHECK(st.favicon_url.length == 0);
    favicon_of(c, bytes, sizeof bytes, &n);
    CHECK(n == 0);
    int cleared = find_kind(&ev, BDK_CONTENTS_EVENT_FAVICON_CHANGED, set + 1);
    REQUIRE(cleared > set);
    CHECK(strcmp(ev.detail[cleared], "{\"url\":\"\"}") == 0);
}

static void favicons_get(const char* page_url, bdk_profile_t profile, t_capture_t* cap) {
    char args[256];
    snprintf(args, sizeof args, "{\"url\":\"%s\",\"size\":16}", page_url);
    bdk_invoke_options_t o;
    memset(&o, 0, sizeof o);
    o.struct_size = sizeof o;
    o.profile = profile;
    t_cap_init(cap);
    REQUIRE(bdk_invoke_named(t_runtime, S("favicons.get"), S(args), &o, t_on_result, NULL, cap,
                             t_on_release) != 0);
    t_pump();
    REQUIRE(cap->results == 1);
}

static void test_favicons_get_answers_the_stored_icon_and_never_fetches(void) {
    bdk_contents_t c = new_page();
    load(c, URL_A);
    t_pump();
    t_capture_t cap;
    favicons_get(URL_A, g_profile, &cap);
    CHECK(!cap.has_error);
    CHECK(strcmp(cap.json, "{\"icon\":null}") == 0); /* nothing stored, nothing fetched */
    if (bdk_harness_set_favicon(c, ICON_A, kPng, sizeof kPng) == BDK_ERR_INVALID_ARGUMENT)
        return;
    /* Kept for the page's URL after the page is gone, as a history row or a favourite needs it. */
    bdk_contents_destroy(c);
    t_pump();
    favicons_get(URL_A, g_profile, &cap);
    CHECK(!cap.has_error);
    CHECK(str_has(S(cap.json), "\"url\":\"" ICON_A "\""));
    CHECK(str_has(S(cap.json), "\"data\":\"iVBORw0KGgo")); /* base64 of the PNG signature */
    favicons_get(URL_B, g_profile, &cap);
    CHECK(strcmp(cap.json, "{\"icon\":null}") == 0);
}

static void test_a_private_profile_keeps_no_favicon(void) {
    t_start_frozen();
    bdk_profile_t p = 0;
    bdk_error_t err = 0;
    REQUIRE(bdk_profile_open_private(t_runtime, &p, &err) == BDK_OK);
    bdk_contents_t c = t_new_contents(p);
    load(c, URL_A);
    t_pump();
    if (bdk_harness_set_favicon(c, ICON_A, kPng, sizeof kPng) == BDK_ERR_INVALID_ARGUMENT)
        return;
    bdk_contents_state_t st;
    state_of(c, &st);
    CHECK(str_is(st.favicon_url, ICON_A)); /* the page shows it */
    t_capture_t cap;
    favicons_get(URL_A, p, &cap);
    CHECK(strcmp(cap.json, "{\"icon\":null}") == 0); /* but it is not stored */
}

static void test_favicons_get_checks_its_arguments(void) {
    t_start_frozen();
    bdk_profile_t p = t_new_profile("Args");
    bdk_invoke_options_t o;
    memset(&o, 0, sizeof o);
    o.struct_size = sizeof o;
    o.profile = p;
    t_capture_t cap;
    t_cap_init(&cap);
    REQUIRE(bdk_invoke_named(t_runtime, S("favicons.get"), S("{\"size\":16}"), &o, t_on_result,
                             NULL, &cap, t_on_release) != 0);
    t_pump();
    CHECK(cap.has_error && strcmp(cap.domain, "broker") == 0 &&
          strcmp(cap.code, "invalidArguments") == 0);
}

/* ---- the certificate ---- */

#define CERT                                                                                       \
    "{\"id\":\"AB12\",\"subject\":\"example.com\",\"issuer\":\"Example CA\","                      \
    "\"validFrom\":1700000000000,\"validUntil\":1800000000000,\"serialNumber\":\"01\","            \
    "\"dnsNames\":[\"example.com\"]}"

static void certificate_of(bdk_contents_t c, char* out, size_t n) {
    bdk_buffer_t b = 0;
    bdk_error_t err = 0;
    REQUIRE(bdk_contents_certificate(c, &b, &err) == BDK_OK);
    t_buffer_text(b, out, n);
}

static void test_a_page_with_no_https_document_has_no_certificate(void) {
    bdk_contents_t c = new_page();
    char json[512];
    certificate_of(c, json, sizeof json);
    CHECK(strcmp(json, "{\"certificate\":null,\"hasException\":false}") == 0);
    bdk_buffer_t b = 0;
    bdk_error_t err = 0;
    CHECK(bdk_contents_certificate(c, NULL, &err) == BDK_ERR_INVALID_ARGUMENT);
    CHECK(bdk_contents_certificate(0, &b, &err) == BDK_ERR_STALE_HANDLE && b == 0);
}

static void test_the_certificate_is_the_committed_documents(void) {
    bdk_contents_t c = new_page();
    if (bdk_harness_script_certificate(t_runtime, URL_A, CERT) == BDK_ERR_INVALID_ARGUMENT)
        return;
    CHECK(bdk_harness_script_certificate(t_runtime, URL_A, "[1]") == BDK_ERR_INVALID_ARGUMENT);
    load(c, URL_A);
    char json[1024];
    certificate_of(c, json, sizeof json);
    CHECK(strcmp(json, "{\"certificate\":null,\"hasException\":false}") == 0); /* not yet */
    t_pump();
    certificate_of(c, json, sizeof json);
    CHECK(strcmp(json, "{\"certificate\":" CERT ",\"hasException\":false}") == 0);
    load(c, URL_B); /* no certificate scripted for it */
    t_pump();
    certificate_of(c, json, sizeof json);
    CHECK(strstr(json, "\"certificate\":null") != NULL);
}

static void test_an_allowed_certificate_error_is_the_hosts_in_its_profile(void) {
    bdk_contents_t c = new_page();
    load(c, URL_A);
    t_pump();
    if (bdk_harness_allow_certificate_error(c) == BDK_ERR_INVALID_ARGUMENT)
        return;
    char json[512];
    certificate_of(c, json, sizeof json);
    CHECK(strstr(json, "\"hasException\":true") != NULL);
    load(c, URL_B); /* the same host */
    t_pump();
    certificate_of(c, json, sizeof json);
    CHECK(strstr(json, "\"hasException\":true") != NULL);
    bdk_contents_t other = t_new_contents(t_new_profile("Other"));
    load(other, URL_A);
    t_pump();
    certificate_of(other, json, sizeof json);
    CHECK(strstr(json, "\"hasException\":false") != NULL);
}

const t_test_t t_page_state_tests[] = {
    {"pagestate.new_page_defaults", test_new_page_shows_about_blank_with_no_favicon},
    {"pagestate.new_page_no_theme_color", test_a_new_page_has_no_theme_color},
    {"pagestate.application_navigation_shows_pending_url",
     test_an_application_navigation_shows_its_url_before_it_commits},
    {"pagestate.stopped_navigation_shows_committed_url",
     test_a_stopped_navigation_shows_the_committed_url_again},
    {"pagestate.reload_keeps_the_url", test_a_reload_does_not_change_the_url},
    {"pagestate.older_struct_size_reads_none",
     test_a_caller_built_before_the_new_fields_reads_none_of_them},
    {"pagestate.muting_reports_audio", test_muting_reports_an_audio_change},
    {"pagestate.changes_report_events", test_page_state_changes_report_their_events},
    {"pagestate.colors_state_and_event", test_the_page_colors_are_state_with_one_event},
    {"pagestate.hovered_link_event", test_the_hovered_link_is_an_event},
    {"pagestate.page_hook_refuses_unknown", test_the_page_hook_refuses_what_it_does_not_know},
    {"pagestate.default_recorder_counts_navigation_events",
     test_the_default_recorder_counts_only_navigation_events},
    {"pagestate.no_favicon_until_declared", test_a_page_has_no_favicon_until_it_declares_one},
    {"pagestate.favicon_state_event_and_document",
     test_the_favicon_is_state_with_an_event_and_goes_with_the_document},
    {"pagestate.favicons_get_stored_never_fetched",
     test_favicons_get_answers_the_stored_icon_and_never_fetches},
    {"pagestate.private_profile_keeps_no_favicon", test_a_private_profile_keeps_no_favicon},
    {"pagestate.favicons_get_checks_arguments", test_favicons_get_checks_its_arguments},
    {"pagestate.no_https_no_certificate", test_a_page_with_no_https_document_has_no_certificate},
    {"pagestate.certificate_is_committed_documents",
     test_the_certificate_is_the_committed_documents},
    {"pagestate.certificate_exception_per_host_and_profile",
     test_an_allowed_certificate_error_is_the_hosts_in_its_profile},
    {NULL, NULL}};
