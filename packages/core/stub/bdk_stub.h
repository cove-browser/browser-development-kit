/* Test hooks of the in-memory stub runtime. Not part of the ABI: a real runtime has its own way to
   run its event loop and to act as a page or a user, and the conformance harness (tests/harness.h)
   hides the difference. */
#ifndef BDK_STUB_H_
#define BDK_STUB_H_

#include "bdk/bdk.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The stub has no event loop of its own. The host (or test) calls this on the UI thread to run
   every queued callback and simulated step, in order, until the queue is empty. Returns the number
   of tasks run. */
BDK_EXPORT size_t bdk_stub_pump(void);

typedef struct bdk_stub_navigation_script {
    size_t struct_size;
    int32_t
        net_error; /* 0: the navigation commits and finishes; otherwise it fails with this error */
    bdk_string_t title; /* empty: the title is the URL */
} bdk_stub_navigation_script_t;

/* Scripts the outcome of every later navigation to url. */
BDK_EXPORT bdk_status_t bdk_stub_script_navigation(bdk_runtime_t, bdk_string_t url,
                                                   const bdk_stub_navigation_script_t*);

/* Scripts a server redirect: every later request for url is redirected to `to`, which is
   requested in turn (and may be redirected again). The navigation policy is asked at each. */
BDK_EXPORT bdk_status_t bdk_stub_script_redirect(bdk_runtime_t, bdk_string_t url, bdk_string_t to);

/* Raises a UI request as Chromium would. The handler registered for the surface is called from the
 * next pump. */
BDK_EXPORT bdk_status_t bdk_stub_raise_ui_request(bdk_runtime_t, uint32_t surface, bdk_contents_t,
                                                  bdk_string_t payload_json);
/* The raiser withdraws the request (the page navigated away, say). */
BDK_EXPORT bdk_status_t bdk_stub_withdraw_ui_requests(bdk_runtime_t);

#define BDK_STUB_UI_NONE 0u
#define BDK_STUB_UI_COMPLETED 1u
#define BDK_STUB_UI_DEFAULTED 2u
#define BDK_STUB_UI_REJECTED 3u
#define BDK_STUB_UI_CANCELLED 4u
#define BDK_STUB_UI_WITHDRAWN 5u
#define BDK_STUB_UI_DISABLED 6u /* the surface is disabled in the configuration */

typedef struct bdk_stub_ui_outcome {
    size_t struct_size;
    uint32_t kind; /* BDK_STUB_UI_*; the outcome of the most recently raised request */
    uint32_t surface;
    char completion[32];
    char arguments_json[128];
} bdk_stub_ui_outcome_t;

BDK_EXPORT bdk_status_t bdk_stub_last_ui_outcome(bdk_runtime_t, bdk_stub_ui_outcome_t* out);

/* Page health (ui-requests.md 5.19). Acts as Chromium finding the page's renderer hung: a
   page_health request of kind "unresponsive" (one per hang); an accept {"action":"terminate"} ends
   the renderer, which the page reports as gone with the reason "killed". bdk_stub_page_responsive
   acts as the renderer answering again and withdraws the question. */
BDK_EXPORT bdk_status_t bdk_stub_page_unresponsive(bdk_contents_t);
BDK_EXPORT bdk_status_t bdk_stub_page_responsive(bdk_contents_t);
/* Acts as the page opening a popup without a gesture. *out_blocked is 1 when the popup blocker
   stopped it: the page's blocked-popup notice (kind "blockedPopups") is raised again with every
   popup blocked since it was last answered, withdrawing the last one. A grant {"popup": id}
   opens that popup as a new-window request; {"always": true} allows the site's popups for the
   profile, so its later popups are not blocked (*out_blocked 0, a new-window request at once). */
BDK_EXPORT bdk_status_t bdk_stub_block_popup(bdk_contents_t, bdk_string_t url,
                                             uint8_t* out_blocked);

/* Open requests (bdk_ui.h): sends the runtime's update to the most recently raised request, and
   reads the last update the application sent it (bdk_ui_update), "" for none. */
BDK_EXPORT bdk_status_t bdk_stub_send_ui_update(bdk_runtime_t, bdk_string_t update_json);
BDK_EXPORT bdk_status_t bdk_stub_last_ui_update(bdk_runtime_t, char* out, size_t cap);

/* Windows (bdk_window.h). Attaches the page to a registered window, as a view entering it would
   (window 0 detaches it): the first page becomes the active one and the window gets an extension
   window identifier, from 1. Focusing an attached page makes it the window's active page. */
BDK_EXPORT bdk_status_t bdk_stub_attach_contents(bdk_contents_t, bdk_window_t);
/* Acts as an extension asking for a change to the window: the window's request handler is called
   later, and bdk_stub_last_window_answer reports its answer (BDK_UI_*, 0 before it is known). */
BDK_EXPORT bdk_status_t bdk_stub_window_request(bdk_window_t, bdk_string_t request_json);
BDK_EXPORT bdk_status_t bdk_stub_last_window_answer(uint32_t* out);
/* Acts as a default presenter asking the window's anchor provider for a role. */
BDK_EXPORT bdk_status_t bdk_stub_window_anchor(bdk_window_t, uint32_t role, double out_rect[4],
                                               uint8_t* out_found);

/* Extensions. Registers the manifest of a package the stub cannot read from disk (kind "crx" and
   the file path, "updateUrl" and the extension id, "store" and "<store>/<id>"; "unpacked" and a
   directory overrides its manifest.json). Registering a newer version for an installed id is what
   extensions.checkForUpdates (or reload, for unpacked) finds. */
BDK_EXPORT bdk_status_t bdk_stub_extension_package(bdk_runtime_t, bdk_string_t kind,
                                                   bdk_string_t key, bdk_string_t manifest_json);
/* How many times bdk_extension_menu_present reached the stub since start. */
BDK_EXPORT bdk_status_t bdk_stub_menus_presented(uint32_t* out);

/* Web apps (web-apps.md). Registers the manifest a page at document_url links, which is what
   webApps.installability, webApps.install and the prompt read; relative URLs in it resolve against
   document_url. */
BDK_EXPORT bdk_status_t bdk_stub_web_app_manifest(bdk_runtime_t, bdk_string_t document_url,
                                                  bdk_string_t manifest_json);
/* Acts as the page calling prompt() on its beforeinstallprompt event: raises a web_app_installs
   request (source "page") for the manifest of the page's URL, and installs into the page's profile
   when it is granted. Fails, raising nothing, with webApps.disabled while web apps are off,
   webApps.privateProfile in a private profile, webApps.gestureRequired without user_gesture and
   webApps.notInstallable when the manifest is missing or not installable. */
BDK_EXPORT bdk_status_t bdk_stub_web_app_prompt(bdk_contents_t, uint8_t user_gesture, bdk_error_t*);
/* Acts as the page calling navigator.setAppBadge (badge_json {"kind":"flag"} or
   {"kind":"count","count":n}) or clearAppBadge ("null"): sets the badge of the installed app whose
   scope holds the page's URL and emits webApps.badgeChanged. webApps.notFound when none does. */
BDK_EXPORT bdk_status_t bdk_stub_web_app_set_badge(bdk_contents_t, bdk_string_t badge_json,
                                                   bdk_error_t*);

/* Certificates (bdk_contents_certificate). Scripts the certificate of every later document at
   url (an https URL; the JSON object of bdk_contents_certificate's "certificate"), and acts as the
   user allowing a certificate error for the page's host in its profile (hasException). */
BDK_EXPORT bdk_status_t bdk_stub_script_certificate(bdk_runtime_t, bdk_string_t url,
                                                    bdk_string_t certificate_json);
BDK_EXPORT bdk_status_t bdk_stub_allow_certificate_error(bdk_contents_t);

/* Page state (bdk_contents.h). Acts as the page changing what Chromium reports about it:
   state_json is an object with any of "audible", "fullscreen", "pictureInPicture" (booleans),
   "hoveredLink" (the URL under the pointer, or null when it leaves a link), and "themeColor" and
   "backgroundColor" ("#rrggbb" or "#rrggbbaa", or null for none). Each member that changes the
   page's state emits its event (AUDIO_CHANGED, FULLSCREEN_CHANGED, PICTURE_IN_PICTURE_CHANGED,
   HOVERED_LINK_CHANGED, and one COLORS_CHANGED for the two colors); an unknown member or a value
   of the wrong kind is BDK_ERR_INVALID_ARGUMENT and changes nothing. */
BDK_EXPORT bdk_status_t bdk_stub_set_page_state(bdk_contents_t, bdk_string_t state_json);
/* Acts as the page's favicon loading: icon_url and its PNG bytes, which bdk_contents_state and
   bdk_contents_favicon then report, with FAVICON_CHANGED. An empty icon_url clears it. In a
   persistent profile the icon is also stored for the page's committed URL, where favicons.get
   finds it after the page has gone, as Chromium's favicon database keeps it. */
BDK_EXPORT bdk_status_t bdk_stub_set_favicon(bdk_contents_t, bdk_string_t icon_url,
                                             bdk_bytes_t png);

/* Media session (bdk_contents_media_session). Acts as the page's players and its Media Session
   API: session_json is a session in the JSON bdk_contents_media_session gives (playback is
   required; actions by name), or null for none; MEDIA_SESSION_CHANGED follows. Malformed JSON is
   BDK_ERR_INVALID_ARGUMENT and changes nothing. bdk_stub_set_media_artwork sets the artwork BDK
   would have fetched (empty: none). The stub's page answers play and pause by changing its
   playback, stop by ending the session, a seek by moving the position and picture-in-picture
   by setting the page's picture_in_picture (bdk_contents_exit_picture_in_picture clears it);
   bdk_stub_media_requests reads every request the application made, in order, comma-separated
   ("play,seekTo:42"). */
BDK_EXPORT bdk_status_t bdk_stub_set_media_session(bdk_contents_t, bdk_string_t session_json);
BDK_EXPORT bdk_status_t bdk_stub_set_media_artwork(bdk_contents_t, bdk_bytes_t png);
BDK_EXPORT bdk_status_t bdk_stub_media_requests(bdk_contents_t, char* out, size_t cap);

/* Delivers a key event to the keyboard handler of the contents. *out_reserved is the reserve
 * callback's answer. */
BDK_EXPORT bdk_status_t bdk_stub_simulate_key(bdk_contents_t, bdk_native_handle_t key_event,
                                              uint8_t* out_reserved);

#ifdef __cplusplus
}
#endif

#endif /* BDK_STUB_H_ */
