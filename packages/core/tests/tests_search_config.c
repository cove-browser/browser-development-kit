/* [search] of bdk.toml (configuration.md 3.9): the first-run engines of a persistent profile. The
 * core adds them through the profile's own search commands the first time it opens, before the
 * open's result, makes the configured one the default and sets search.suggestions; never again
 * (what the user changes stays), never in a private profile. A malformed table fails the start. */
#include <stdlib.h>

#include "harness_broker.h"
#include "test_support.h"

#define SEARCH                                                                                     \
    "\"search\":{\"default\":\"ddg\",\"suggestions\":false,\"engines\":{"                          \
    "\"ddg\":{\"name\":\"Example Search\",\"keyword\":\"ddg\","                                    \
    "\"search_url\":\"https://duckduckgo.com/?q={searchTerms}\","                                  \
    "\"suggest_url\":\"https://duckduckgo.com/ac/?q={searchTerms}&type=list\"},"                   \
    "\"kagi\":{\"name\":\"Other "                                                                  \
    "Search\",\"search_url\":\"https://kagi.com/search?q={searchTerms}\"}}}"

/* Opens the profile `id` and pumps until the open answers: the first open seeds, and the engine's
   search service loads its database off the UI thread, which a single pump does not wait for. */
static bdk_profile_t open_seeded(const char* id) {
    t_capture_t cap;
    t_cap_init(&cap);
    bdk_profile_t p = 0;
    REQUIRE(bdk_profile_open(t_runtime, S(id), &p, t_on_result, &cap, t_on_release) != 0);
    for (int i = 0; i < 400 && cap.results == 0; ++i)
        t_pump();
    REQUIRE(cap.results == 1 && !cap.has_error && p != 0);
    return p;
}

static bdk_profile_t new_seeded_profile(const char* name, char* id, size_t n) {
    t_create_profile(name, id, n);
    return open_seeded(id);
}

static void call(const char* command, const char* args, bdk_profile_t profile, t_capture_t* cap) {
    bdk_invoke_options_t o;
    memset(&o, 0, sizeof o);
    o.struct_size = sizeof o;
    o.profile = profile;
    t_cap_init(cap);
    REQUIRE(bdk_invoke_named(t_runtime, S(command), S(args), &o, t_on_result, NULL, cap,
                             t_on_release) != 0);
    for (int i = 0; i < 400 && cap->results == 0; ++i)
        t_pump();
    REQUIRE(cap->results == 1);
}

/* The JSON of the engine named `name` in `json`, from its start to its "source" (its last member;
   URLs hold braces), copied into out; 0 when there is none. */
static int engine_named(const char* json, const char* name, char* out, size_t n) {
    char needle[96];
    snprintf(needle, sizeof needle, "\"name\":\"%s\"", name);
    const char* at = strstr(json, needle);
    if (!at)
        return 0;
    const char* start = at;
    while (start > json && *start != '{')
        --start;
    const char* end = strstr(at, "\"source\"");
    snprintf(out, n, "%.*s", end ? (int)(end - start + 1) : 0, start);
    return 1;
}

static void test_the_first_open_adds_the_configured_engines(void) {
    t_config_extra = SEARCH;
    t_start_frozen();
    char id[64];
    bdk_profile_t p = new_seeded_profile("Search", id, sizeof id);
    t_capture_t cap;
    call("search.engines", "{}", p, &cap);
    REQUIRE(!cap.has_error);
    char ddg[512], kagi[512];
    REQUIRE(engine_named(cap.json, "Example Search", ddg, sizeof ddg));
    REQUIRE(engine_named(cap.json, "Other Search", kagi, sizeof kagi));
    CHECK(strstr(ddg, "\"isDefault\":true") != NULL);
    CHECK(strstr(ddg, "\"keyword\":\"ddg\"") != NULL);
    CHECK(strstr(kagi, "\"isDefault\":false") != NULL);
    CHECK(strstr(kagi, "\"keyword\":\"kagi\"") != NULL); /* no keyword: the engine's identifier */
    call("settings.get", "{\"key\":\"search.suggestions\"}", p, &cap);
    CHECK(strcmp(cap.json, "{\"value\":false}") == 0);
}

static void test_what_the_user_removes_stays_removed(void) {
    t_config_extra = SEARCH;
    t_start_frozen();
    char id[64];
    bdk_profile_t p = new_seeded_profile("Kept", id, sizeof id);
    t_capture_t cap;
    call("search.engines", "{}", p, &cap);
    char kagi[512];
    REQUIRE(engine_named(cap.json, "Other Search", kagi, sizeof kagi));
    char engine_id[64];
    REQUIRE(t_json_string(kagi, "id", engine_id, sizeof engine_id));
    char args[128];
    snprintf(args, sizeof args, "{\"id\":\"%s\"}", engine_id);
    call("search.removeEngine", args, p, &cap);
    CHECK(!cap.has_error);
    bdk_error_t err = 0;
    REQUIRE(bdk_profile_close(p, &err) == BDK_OK);
    t_pump();
    p = open_seeded(id);
    call("search.engines", "{}", p, &cap);
    CHECK(!engine_named(cap.json, "Other Search", kagi,
                        sizeof kagi)); /* a second open adds nothing */
    CHECK(engine_named(cap.json, "Example Search", kagi, sizeof kagi));
}

static void test_a_private_profile_is_not_seeded(void) {
    t_config_extra = SEARCH;
    t_start_frozen();
    bdk_profile_t p = 0;
    bdk_error_t err = 0;
    REQUIRE(bdk_profile_open_private(t_runtime, &p, &err) == BDK_OK);
    t_capture_t cap;
    call("search.engines", "{}", p, &cap);
    char found[512];
    CHECK(!engine_named(cap.json, "Other Search", found, sizeof found));
}

static void test_a_malformed_table_fails_the_start(void) {
    static const char kBadSuggestions[] =
        "\"search\":{\"default\":\"x\",\"suggestions\":1,\"engines\":{\"x\":{\"name\":\"X\","
        "\"search_url\":\"https://x.test/?q={searchTerms}\"}}}";
    const char* bad[] = {
        "\"search\":{\"default\":\"x\",\"engines\":{}}",                       /* no such engine */
        "\"search\":{\"default\":\"x\",\"engines\":{\"x\":{\"name\":\"X\"}}}", /* no search_url */
        "\"search\":{\"engines\":{}}",
        kBadSuggestions,
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        t_config_extra = bad[i];
        bdk_start_config_t c;
        t_fill_start_config(&c);
        bdk_error_t err = 0;
        CHECK(bdk_runtime_start(&c, &t_runtime, &err) == BDK_ERR_FAILED);
        CHECK(t_error_is(err, "config", "resolvedInvalid"));
        t_pump();
    }
    t_config_extra = NULL;
}

/* An open cancelled while the engines are added leaves the profile closed, so it opens again; the
   marker is not set, so that open seeds. */
static void test_an_open_cancelled_while_seeding_leaves_the_profile_closed(void) {
    t_config_extra = SEARCH;
    t_start_frozen();
    char id[64];
    t_create_profile("Cancelled", id, sizeof id);
    if (bdk_harness_hold_services(t_runtime, 1) != BDK_OK)
        return; /* a runtime with no broker test hooks */
    t_capture_t cap;
    t_cap_init(&cap);
    bdk_profile_t p = 0;
    bdk_call_t open = bdk_profile_open(t_runtime, S(id), &p, t_on_result, &cap, t_on_release);
    REQUIRE(open != 0);
    t_pump(); /* the backend has opened it; the first engine waits in the held service */
    CHECK(cap.results == 0);
    REQUIRE(bdk_call_cancel(open) == BDK_OK);
    t_pump();
    CHECK(cap.results == 1 && cap.has_error && strcmp(cap.code, "cancelled") == 0);
    REQUIRE(bdk_harness_hold_services(t_runtime, 0) == BDK_OK);
    REQUIRE(bdk_harness_release_held_commands(t_runtime) == BDK_OK);
    t_pump();
    bdk_profile_t again = open_seeded(id); /* not profile.inUse */
    t_capture_t engines;
    call("search.engines", "{}", again, &engines);
    char found[512];
    CHECK(engine_named(engines.json, "Example Search", found, sizeof found));
}

const t_test_t t_search_config_tests[] = {
    {"searchconfig.first_open_adds_engines", test_the_first_open_adds_the_configured_engines},
    {"searchconfig.removed_stays_removed", test_what_the_user_removes_stays_removed},
    {"searchconfig.private_profile_not_seeded", test_a_private_profile_is_not_seeded},
    {"searchconfig.malformed_fails_start", test_a_malformed_table_fails_the_start},
    {"searchconfig.cancelled_open_closes_profile",
     test_an_open_cancelled_while_seeding_leaves_the_profile_closed},
    {NULL, NULL}};
