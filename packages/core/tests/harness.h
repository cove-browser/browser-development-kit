/* What the conformance suite needs from the runtime under test beyond the ABI itself: a way to run
   the UI thread's pending work, a second thread, and test-only ways to act as a page or as
   Chromium. Each runtime under test provides one implementation (harness_stub.cc for the stub). The
   suite itself includes only bdk/bdk.h and this header, so the same tests link against a real
   runtime. Plain C. */
#ifndef BDK_TEST_HARNESS_H_
#define BDK_TEST_HARNESS_H_

#include "bdk/bdk.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Adjusts a start configuration the suite filled in, for what this runtime needs to start (a data
   directory, a browser name). Called last by t_fill_start_config. */
void bdk_harness_prepare_start_config(bdk_start_config_t* config);

/* Puts the page's view on screen, in one window shared by every page this is called for. A runtime
   with no views does nothing. Focus needs it: a real page takes focus only in a window. */
void bdk_harness_attach_view(bdk_contents_t contents);

/* The session-state format the runtime writes, such as "BDKSTUB1". Tests that craft states byte by
   byte run only for the format they were written for. */
const char* bdk_harness_session_format(void);

/* Writes a session state of a newer format than the runtime reads into out (at most cap bytes) and
   returns its length. */
size_t bdk_harness_newer_session_state(uint8_t* out, size_t cap);

/* Non-zero when a start may name a data directory of its own in user_data_path_override. A runtime
   that keeps one data directory per process (the engine: Chromium starts once) returns 0, and the
   tests of the profile snapshot and downgrade policy (tests_profile_versions.c) are skipped. */
int bdk_harness_own_data_directory(void);

/* Runs every pending callback and simulated step on the calling (UI) thread until idle. Returns the
 * count. */
size_t bdk_harness_pump(void);

/* Runs fn(ctx) on a different thread and returns after it finishes. */
void bdk_harness_run_on_other_thread(void (*fn)(void*), void* ctx);

/* Scripts the outcome of every later navigation to url. net_error 0 succeeds; title may be NULL. */
bdk_status_t bdk_harness_script_navigation(bdk_runtime_t, const char* url, int32_t net_error,
                                           const char* title);

/* Acts as Chromium raising a UI request. The registered handler is called during a later pump. */
bdk_status_t bdk_harness_raise_ui_request(bdk_runtime_t, uint32_t surface, bdk_contents_t,
                                          const char* payload_json);
/* Acts as Chromium withdrawing every request that is not completed. */
bdk_status_t bdk_harness_withdraw_ui_requests(bdk_runtime_t);

#define BDK_HARNESS_UI_NONE 0u
#define BDK_HARNESS_UI_COMPLETED 1u
#define BDK_HARNESS_UI_DEFAULTED 2u
#define BDK_HARNESS_UI_REJECTED 3u
#define BDK_HARNESS_UI_CANCELLED 4u
#define BDK_HARNESS_UI_WITHDRAWN 5u
#define BDK_HARNESS_UI_DISABLED 6u

typedef struct bdk_harness_ui_outcome {
    uint32_t kind; /* what happened to the most recently raised request */
    char completion[32];
    char arguments_json[128];
} bdk_harness_ui_outcome_t;

bdk_status_t bdk_harness_last_ui_outcome(bdk_runtime_t, bdk_harness_ui_outcome_t* out);

/* Page health (ui-requests.md 5.19). Acts as Chromium finding the page's renderer hung, the
   renderer answering again, and the popup blocker stopping a popup the page opened without a
   gesture (*out_blocked is 0 when the site's popups are allowed and the popup opened). A runtime
   that cannot act so answers BDK_ERR_INVALID_ARGUMENT, and the tests that need it are skipped; the
   engine's own scenarios use real pages. */
bdk_status_t bdk_harness_page_unresponsive(bdk_contents_t);
bdk_status_t bdk_harness_page_responsive(bdk_contents_t);
bdk_status_t bdk_harness_block_popup(bdk_contents_t, const char* url, uint8_t* out_blocked);

/* Page state (bdk_contents.h). Acts as the page changing what Chromium reports about it
   (state_json as bdk_stub_set_page_state: "audible", "fullscreen", "pictureInPicture",
   "hoveredLink", "themeColor", "backgroundColor"), and as its favicon loading (icon_url and PNG
   bytes; "" clears it). A runtime that cannot act so answers BDK_ERR_INVALID_ARGUMENT, and the
   tests that need it are skipped; the engine's own scenarios use real pages. */
bdk_status_t bdk_harness_set_page_state(bdk_contents_t, const char* state_json);
bdk_status_t bdk_harness_set_favicon(bdk_contents_t, const char* icon_url, const uint8_t* png,
                                     size_t length);

/* Certificates (bdk_contents_certificate). Scripts the certificate of later documents at an https
   url, and acts as the user allowing a certificate error for the page's host.
   BDK_ERR_INVALID_ARGUMENT on a runtime without them (the engine's scenarios use real hosts). */
bdk_status_t bdk_harness_script_certificate(bdk_runtime_t, const char* url,
                                            const char* certificate_json);
bdk_status_t bdk_harness_allow_certificate_error(bdk_contents_t);

/* Media session (bdk_contents_media_session). Acts as the page's players and Media Session API
   (session_json as bdk_stub_set_media_session; "null" for none) and their artwork, and reads
   what the application asked of the session ("play,seekTo:42"). BDK_ERR_INVALID_ARGUMENT on a
   runtime without them, as above. */
bdk_status_t bdk_harness_set_media_session(bdk_contents_t, const char* session_json);
bdk_status_t bdk_harness_set_media_artwork(bdk_contents_t, const uint8_t* png, size_t length);
bdk_status_t bdk_harness_media_requests(bdk_contents_t, char* out, size_t cap);

/* Acts as the native view delivering a key event to the contents' keyboard handler. */
bdk_status_t bdk_harness_simulate_key(bdk_contents_t, uint8_t* out_reserved);

#ifdef __cplusplus
}
#endif

#endif /* BDK_TEST_HARNESS_H_ */
