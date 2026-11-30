/* Engine scenarios for the page state of T-ABI-03's catch-up (bdk_contents.h): a real page's
   favicon reaches the state, the event and the profile's favicon database (favicons.get, which
   reads and never fetches), HTML fullscreen and the link under the pointer report their events.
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

static int start_server(void) {
    unsigned char icon[1024];
    const size_t icon_length = t_http_test_icon(icon, sizeof icon);
    const t_http_route_t routes[] = {
        {"/page.html", "text/html", kPage, sizeof kPage - 1, NULL},
        {"/icon.png", "image/png", icon, icon_length, NULL},
    };
    return t_http_start(routes, 2);
}

static bdk_profile_t g_profile;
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

/* A runtime, a profile and one page that loaded the server's page, shown in a window. */
static bdk_contents_t start(void) {
    t_start_frozen();
    g_profile = t_new_profile("PageState");
    bdk_contents_t c = t_new_contents(g_profile);
    t_ev_init_all(&g_ev);
    REQUIRE(bdk_contents_subscribe(c, t_on_contents_event, &g_ev, t_on_event_release) != 0);
    bdk_harness_engine_show(c, 1);
    bdk_error_t err = 0;
    REQUIRE(bdk_contents_load(c, S(t_http_url("/page.html")), &err) == BDK_OK);
    REQUIRE(wait_for_event(BDK_CONTENTS_EVENT_LOAD_FINISHED, NULL) >= 0);
    return c;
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

/* The page's <link rel=icon> loads: FAVICON_CHANGED names it, the state has its URL and the
   image is PNG; the profile's database then answers favicons.get for the page's URL. */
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
    bdk_buffer_t png = 0;
    bdk_error_t err = 0;
    REQUIRE(bdk_contents_favicon(c, &png, &err) == BDK_OK);
    bdk_bytes_t bytes = bdk_buffer_bytes(png);
    CHECK(bytes.length > 8 && memcmp(bytes.data, "\x89PNG", 4) == 0);
    bdk_release(png);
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

/* HTML fullscreen through the default presenter reports entering and leaving. */
static void test_engine_html_fullscreen_reports_its_changes(void) {
    if (!start_server()) {
        printf("    skipped: no loopback socket\n");
        return;
    }
    bdk_contents_t c = start();
    t_ev_init_all(&g_ev); /* the load's events are not this scenario's */
    REQUIRE(bdk_contents_focus(c) == BDK_OK);
    REQUIRE(bdk_testing_execute_script(c, S("document.documentElement.requestFullscreen()"), 1) ==
            BDK_OK);
    CHECK(wait_for_event(BDK_CONTENTS_EVENT_FULLSCREEN_CHANGED, "true") >= 0);
    bdk_contents_state_t st;
    state_of(c, &st);
    CHECK(st.fullscreen == 1);
    REQUIRE(bdk_testing_execute_script(c, S("document.exitFullscreen()"), 1) == BDK_OK);
    CHECK(wait_for_event(BDK_CONTENTS_EVENT_FULLSCREEN_CHANGED, "false") >= 0);
    state_of(c, &st);
    CHECK(st.fullscreen == 0);
    finish(c);
}

/* The pointer over the page's link names it; leaving the link reports none. */
static void test_engine_the_link_under_the_pointer_is_reported(void) {
    if (!start_server()) {
        printf("    skipped: no loopback socket\n");
        return;
    }
    bdk_contents_t c = start();
    t_ev_init_all(&g_ev); /* the load's events are not this scenario's */
    char args[128];
    snprintf(args, sizeof args, "{\"contents\":\"%llu\",\"x\":50,\"y\":50}", (unsigned long long)c);
    char out[64];
    REQUIRE(bdk_testing_command(t_runtime, S("input.mouseMove"), S(args), out, sizeof out) ==
            BDK_OK);
    const char* linked = t_http_url("/linked.html");
    int over = -1;
    for (int i = 0; i < 300 && over < 0; ++i) {
        for (int k = 0; k < g_ev.count && over < 0; ++k) {
            if (g_ev.kind[k] == BDK_CONTENTS_EVENT_HOVERED_LINK_CHANGED &&
                strcmp(g_ev.url[k], linked) == 0)
                over = k;
        }
        t_pump();
        bdk_testing_run_for(0.05);
    }
    CHECK(over >= 0);
    snprintf(args, sizeof args, "{\"contents\":\"%llu\",\"x\":400,\"y\":400}",
             (unsigned long long)c);
    REQUIRE(bdk_testing_command(t_runtime, S("input.mouseMove"), S(args), out, sizeof out) ==
            BDK_OK);
    int left = -1;
    for (int i = 0; i < 300 && left < 0; ++i) {
        for (int k = over + 1; k < g_ev.count && left < 0; ++k) {
            if (g_ev.kind[k] == BDK_CONTENTS_EVENT_HOVERED_LINK_CHANGED && g_ev.url[k][0] == '\0')
                left = k;
        }
        t_pump();
        bdk_testing_run_for(0.05);
    }
    CHECK(left > over);
    finish(c);
}

const t_test_t t_engine_page_state_tests[] = {
    {"engine.pagestate.favicon_state_event_and_database",
     test_engine_a_page_favicon_reaches_state_event_and_database},
    {"engine.pagestate.html_fullscreen_events", test_engine_html_fullscreen_reports_its_changes},
    {"engine.pagestate.hovered_link_events", test_engine_the_link_under_the_pointer_is_reported},
    {NULL, NULL}};
