/* BDK C ABI: WebContents lifecycle, navigation, state and events. See c-abi.md sections 5.2
   and 5.3. Signatures are PROVISIONAL where c-abi.md only names a function (it gives the event
   struct and the subscribe functions in full). Named in c-abi.md but not declared, because nothing
   states their shape: bdk_contents_prune, _perform_command, _can_perform_command,
   _set_host_context (conditional on decision D1). */
#ifndef BDK_CONTENTS_H_
#define BDK_CONTENTS_H_

#include "bdk_base.h"
#include "bdk_ids.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct bdk_contents_options {
    size_t struct_size;
    bdk_profile_t profile;    /* required */
    bdk_string_t initial_url; /* empty: about:blank */
} bdk_contents_options_t;

/* Created in the given profile. Released by bdk_contents_destroy (or bdk_release). Requires the
   registrations to be frozen (BDK_ERR_NOT_STARTED before). */
BDK_EXPORT bdk_status_t bdk_contents_create(bdk_runtime_t, const bdk_contents_options_t*,
                                            bdk_contents_t* out, bdk_error_t*);
/* Asks the page to close. Emits BDK_CONTENTS_EVENT_CLOSED. The handle stays valid until destroyed.
 */
BDK_EXPORT bdk_status_t bdk_contents_close(bdk_contents_t, bdk_error_t*);
/* Releases the handle and destroys the page. */
BDK_EXPORT bdk_status_t bdk_contents_destroy(bdk_contents_t);

/* Navigation. Each starts a navigation and returns; progress arrives as events. */
BDK_EXPORT bdk_status_t bdk_contents_load(bdk_contents_t, bdk_string_t url, bdk_error_t*);
BDK_EXPORT bdk_status_t bdk_contents_reload(bdk_contents_t, uint8_t bypass_cache, bdk_error_t*);
BDK_EXPORT bdk_status_t bdk_contents_stop(bdk_contents_t, bdk_error_t*);
BDK_EXPORT bdk_status_t bdk_contents_go_to_offset(bdk_contents_t, int32_t offset, bdk_error_t*);
BDK_EXPORT bdk_status_t bdk_contents_go_to_index(bdk_contents_t, int32_t index, bdk_error_t*);
/* JSON {"current":int,"entries":[{"url","title"}]} in a buffer the caller releases. */
BDK_EXPORT bdk_status_t bdk_contents_entries(bdk_contents_t, bdk_buffer_t* out_json, bdk_error_t*);

/* Navigation policy (T-SWF-10, swift-api.md 6.3). With a handler set, the application is asked
   before a navigation of a page's main frame sends its request, and again at each server redirect,
   and the navigation waits for the answer. It is asked for the application's own loads, reloads
   and history navigations, the page's links, scripts and form submissions, and the first
   navigation of a page the web or an extension opened. It is not asked for subframes, same-document
   navigations, a page restored from the back/forward cache or activated from a prerender (the
   navigation that loaded it was asked), or the start of a navigation a redirect decision began.
   With no handler nothing is asked and nothing changes.

   The handler is called later, on the UI thread, after BDK_CONTENTS_EVENT_NAVIGATION_STARTED, with
   navigation_json {"url", "type": "load" | "reload" | "history", "method", "isUserInitiated",
   "isRedirect", "redirectedFrom"? (a server redirect: the URL it came from), "initiator": {"kind":
   "application" | "page" | "browser", "origin"?}, "isPrerender"}. URLs are as the application sees
   them (branded for an internal page). The decision handle is answered once, now or later, with
   bdk_navigation_policy_decide. There is no timeout. The handle goes stale, and the answer is not
   needed, when the navigation ends first: stopped, superseded or the page closed.

   BDK_NAVIGATION_ALLOW lets it go on. BDK_NAVIGATION_CANCEL ends it with no request sent (the page
   stays where it is): BDK_CONTENTS_EVENT_NAVIGATION_FAILED with net_error -3 and detail
   {"code":"cancelledByPolicy"}. BDK_NAVIGATION_REDIRECT ends it the same way with
   {"code":"redirectedByPolicy","redirectUrl"} and loads redirect_url in the same page as
   bdk_contents_load would: a GET with no body or referrer, with the application's authority. The
   start of that load is not asked, its server redirects are; the twenty-first redirect decision in
   a row without a commit is refused with net error -310 (ERR_TOO_MANY_REDIRECTS), as a server
   redirect loop is. A prerender that is not allowed is discarded. */
typedef void (*bdk_navigation_policy_cb)(void* context, bdk_context_t decision,
                                         bdk_contents_t contents, bdk_string_t navigation_json);
/* Sets the runtime's handler, at any time while it runs, replacing (and releasing) the previous
   one; a null callback removes it. Decisions already asked stay answerable. BDK owns the context
   until replacement or shutdown. */
BDK_EXPORT bdk_status_t bdk_navigation_policy_set_handler(bdk_runtime_t, bdk_navigation_policy_cb,
                                                          void* ctx, bdk_release_cb, bdk_error_t*);
/* action is a BDK_NAVIGATION_*; redirect_url is read only for BDK_NAVIGATION_REDIRECT. An unknown
   action or an implausible redirect URL is BDK_ERR_INVALID_ARGUMENT and leaves the decision open;
   a decision answered already or withdrawn is BDK_ERR_STALE_HANDLE. The answer takes effect on a
   later task. */
BDK_EXPORT bdk_status_t bdk_navigation_policy_decide(bdk_context_t decision, uint32_t action,
                                                     bdk_string_t redirect_url, bdk_error_t*);

/* Filled by bdk_contents_state. The caller sets struct_size to the size it was built with; the
   callee writes only those bytes. The strings are borrowed: valid until the next
   bdk_contents_state call on the same contents or until it is destroyed.

   Each field has an event that reports its changes: URL_CHANGED (url and display_url, detail
   {"url","displayUrl"}), TITLE_CHANGED, AUDIO_CHANGED (detail {"audio"}), CAPTURE_CHANGED,
   VISIBILITY_CHANGED, FOCUS_CHANGED, FAVICON_CHANGED (detail {"url"}: favicon_url),
   FULLSCREEN_CHANGED (detail {"fullscreen"}), PICTURE_IN_PICTURE_CHANGED (detail
   {"pictureInPicture"}) and COLORS_CHANGED (theme_color and background_color, detail
   {"themeColor","backgroundColor"}: each "#rrggbbaa", or null for none); loading and progress
   follow the navigation events. */
typedef struct bdk_contents_state {
    size_t struct_size;
    bdk_string_t url;
    bdk_string_t title;
    uint8_t loading;
    double progress;     /* 0.0 to 1.0 */
    uint32_t security;   /* BDK_SECURITY_* */
    uint32_t audio;      /* BDK_AUDIO_* flags */
    uint32_t capture;    /* BDK_CAPTURE_* flags */
    uint32_t visibility; /* BDK_VISIBILITY_* */
    uint8_t focused;
    double zoom; /* 1.0 is 100 percent */
    /* Added (T-ABI-03, swift-api.md 6.2). What an address field may show, by Chromium's rules
       against spoofing: the pending URL of a navigation the application started while it is in
       progress, otherwise url. Branded for an internal page, like url. */
    bdk_string_t display_url;
    /* The URL of the page's favicon, empty when it has none; bdk_contents_favicon gives the
       image. */
    bdk_string_t favicon_url;
    uint8_t fullscreen;         /* the page is in HTML fullscreen */
    uint8_t picture_in_picture; /* a video of the page is in a picture-in-picture window */
    /* The page's colors, as 0xAARRGGBB, for chrome that takes on the page's color; 0 when it has
       none. theme_color is the one its <meta name="theme-color"> declares (for the color scheme
       it renders in), background_color the one its document paints behind its content. */
    uint32_t theme_color;
    uint32_t background_color;
} bdk_contents_state_t;

BDK_EXPORT bdk_status_t bdk_contents_state(bdk_contents_t, bdk_contents_state_t* inout,
                                           bdk_error_t*);

/* The certificate of the page's committed document (swift-api.md 6.2, the security state's
   certificate summary), as JSON in a buffer the caller releases:
   {"certificate": null (no certificate: not https, an internal page, nothing committed) or
                   {"id": the SHA-256 fingerprint of the chain, upper-case hex,
                    "subject", "issuer": display names,
                    "validFrom", "validUntil": milliseconds since 1970,
                    "serialNumber": upper-case hex,
                    "dnsNames": [the subject alternative names that are DNS names]},
    "hasException": whether the user allowed a certificate error for the page's host in this
                    profile (proceeding through a certificate interstitial)}.
   It changes with each committed navigation; security tells the level. */
BDK_EXPORT bdk_status_t bdk_contents_certificate(bdk_contents_t, bdk_buffer_t* out_json,
                                                 bdk_error_t*);

/* The page's favicon (the one favicon_url names) as PNG bytes, in a buffer the caller releases:
   empty when the page has none. The largest bitmap Chromium loaded, which on macOS is up to 32
   pixels, for a 16-point icon on a high-density display. BDK never fetches it for the application;
   it is what the page declared and Chromium loaded. */
BDK_EXPORT bdk_status_t bdk_contents_favicon(bdk_contents_t, bdk_buffer_t* out_png, bdk_error_t*);

/* Serialised navigation state, as a buffer the caller releases. Restoring it replaces the entries.
   A buffer from a newer format fails with contents.stateTooNew. */
BDK_EXPORT bdk_status_t bdk_contents_session_state(bdk_contents_t, bdk_buffer_t* out, bdk_error_t*);
BDK_EXPORT bdk_status_t bdk_contents_restore(bdk_contents_t, bdk_bytes_t state, bdk_error_t*);

BDK_EXPORT bdk_status_t bdk_contents_set_muted(bdk_contents_t, uint8_t muted, bdk_error_t*);
BDK_EXPORT bdk_status_t bdk_contents_set_zoom(bdk_contents_t, double zoom, bdk_error_t*);
BDK_EXPORT bdk_status_t bdk_contents_set_user_agent(bdk_contents_t, bdk_string_t user_agent,
                                                    bdk_error_t*);

/* Added (S15). The handle stays valid across a discard. */
BDK_EXPORT bdk_status_t bdk_contents_discard(bdk_contents_t, bdk_error_t*);
BDK_EXPORT bdk_status_t bdk_contents_set_auto_discardable(bdk_contents_t, uint8_t discardable,
                                                          bdk_error_t*);

/* Find in page and printing, started by the application (T-SWF-07). Results arrive as
   BDK_CONTENTS_EVENT_FIND_RESULT events on the contents subscription, with detail_json
   {"matchCount":int,"activeIndex":int,"rect":{"x","y","width","height"},"final":bool}.
   activeIndex is 1-based and 0 when no match is active; rect is the active match in view
   coordinates (all zero when none); final is false while the count is still growing. Starting a
   search with empty text clears it and reports zero matches. */
typedef struct bdk_find_options {
    size_t struct_size;
    uint8_t match_case; /* 0: case-insensitive */
} bdk_find_options_t;

/* Starts (or restarts) a search. options may be NULL for the defaults. */
BDK_EXPORT bdk_status_t bdk_contents_find_start(bdk_contents_t, bdk_string_t text,
                                                const bdk_find_options_t* options, bdk_error_t*);
/* Move the active match. With no search in progress they do nothing. */
BDK_EXPORT bdk_status_t bdk_contents_find_next(bdk_contents_t, bdk_error_t*);
BDK_EXPORT bdk_status_t bdk_contents_find_previous(bdk_contents_t, bdk_error_t*);
/* Ends the search; clear_selection also deselects the active match. */
BDK_EXPORT bdk_status_t bdk_contents_find_stop(bdk_contents_t, uint8_t clear_selection,
                                               bdk_error_t*);
/* Raises a `find` UI request (BDK_SURFACE_FIND): the application's handler, else the default find
   bar. */
BDK_EXPORT bdk_status_t bdk_contents_find_present(bdk_contents_t, bdk_error_t*);
/* Raises a `printing` UI request (BDK_SURFACE_PRINTING) as the print command does. */
BDK_EXPORT bdk_status_t bdk_contents_print(bdk_contents_t, bdk_error_t*);

/* Page commands (T-SWF-06, swift-api.md section 9): what a menu item or toolbar button invokes on
   a page. command is a BDK_PAGE_COMMAND_*; an unknown one is BDK_ERR_INVALID_ARGUMENT.
   can_perform writes 1 when the command would do something now, as Chromium would enable it, and
   0 otherwise. perform on a command that cannot be performed fails with contents.commandDisabled.
   find and print raise the same UI requests as bdk_contents_find_present and bdk_contents_print. */
BDK_EXPORT bdk_status_t bdk_contents_can_perform_command(bdk_contents_t, uint32_t command,
                                                         uint8_t* out_enabled, bdk_error_t*);
BDK_EXPORT bdk_status_t bdk_contents_perform_command(bdk_contents_t, uint32_t command,
                                                     bdk_error_t*);
/* Sets the zoom level for this page only (BDK_ZOOM_SCOPE_PAGE) or for every page of its site
   (BDK_ZOOM_SCOPE_SITE, Chromium's per-site level, kept by the profile). bdk_contents_set_zoom is
   the page scope. zoom is a factor; 1 is the default. An unknown scope is
   BDK_ERR_INVALID_ARGUMENT. */
BDK_EXPORT bdk_status_t bdk_contents_set_zoom_scoped(bdk_contents_t, double zoom, uint32_t scope,
                                                     bdk_error_t*);
/* Opens the video of the page's media session in a picture-in-picture window, as the session's
   enterpictureinpicture action does (the page's own handler when it registered one, otherwise the
   session's one playing video). contents.commandDisabled when the session does not offer it now
   (no session, no video, or more than one): the session's actions have "enterPictureInPicture".
   The window opens on a later task; PICTURE_IN_PICTURE_CHANGED reports it. */
BDK_EXPORT bdk_status_t bdk_contents_enter_picture_in_picture(bdk_contents_t, bdk_error_t*);
/* Closes the page's picture-in-picture window, if it has one; otherwise does nothing. */
BDK_EXPORT bdk_status_t bdk_contents_exit_picture_in_picture(bdk_contents_t, bdk_error_t*);

/* The page's media session (swift-api.md 6.7): Chromium's session for the page, which follows its
   players and what the page declared through the Media Session API. JSON in a buffer the caller
   releases: null while the page has no media session, otherwise
   {"title","artist","album" (strings, absent when unknown),
    "artwork":[{"url","type"?,"sizes":[{"width","height"}]}],
    "playback":"playing"|"paused",
    "position":{"duration": seconds, or null for live media,"elapsed": seconds,"rate",
                "updatedAt": milliseconds since 1970 when elapsed was measured} or null,
    "hasVideo": bool,
    "actions":["play","pause","stop","previousTrack","nextTrack","seekBackward","seekForward",
               "seekTo","skipAd","enterPictureInPicture","exitPictureInPicture"]: what the session
               offers now}.
   BDK_CONTENTS_EVENT_MEDIA_SESSION_CHANGED reports each change, with the same JSON as detail. */
BDK_EXPORT bdk_status_t bdk_contents_media_session(bdk_contents_t, bdk_buffer_t* out_json,
                                                   bdk_error_t*);
/* The session's artwork as PNG, which BDK fetched through the page (the application never fetches
   it); empty while there is none. MEDIA_SESSION_CHANGED follows when it arrives or changes. */
BDK_EXPORT bdk_status_t bdk_contents_media_artwork(bdk_contents_t, bdk_buffer_t* out_png,
                                                   bdk_error_t*);
/* Asks the session for one BDK_MEDIA_ACTION_* (not SEEK_TO, which bdk_contents_media_seek takes).
   Anything else, or several, is BDK_ERR_INVALID_ARGUMENT; an action the session does not offer
   now, or a page with no session, is contents.commandDisabled. The page acts on a later task and
   MEDIA_SESSION_CHANGED reports the outcome. */
BDK_EXPORT bdk_status_t bdk_contents_media_perform(bdk_contents_t, uint32_t action, bdk_error_t*);
/* Moves playback to `seconds` from the start (finite, not negative: BDK_ERR_INVALID_ARGUMENT
   otherwise). contents.commandDisabled unless the session offers SEEK_TO. */
BDK_EXPORT bdk_status_t bdk_contents_media_seek(bdk_contents_t, double seconds, bdk_error_t*);

/* Events (section 5.3). The struct and every string in it are valid until the callback returns.
   BDK_CONTENTS_EVENT_HOVERED_LINK_CHANGED reports the link under the pointer, for a status bar:
   url is the link's URL, empty when the pointer left it (detail {}). */
typedef struct bdk_contents_event {
    size_t struct_size;
    uint32_t kind; /* BDK_CONTENTS_EVENT_* from bdk_ids.h */
    bdk_contents_t contents;
    bdk_string_t url;
    bdk_string_t detail_json; /* fields specific to the kind */
    int32_t net_error;
    uint32_t flags; /* BDK_EVENT_FLAG_*: main frame, same document, user initiated, error page */
} bdk_contents_event_t;

typedef void (*bdk_contents_event_cb)(void* context, const bdk_contents_event_t*);

/* Events are delivered in order, on the UI thread, never synchronously from a call that causes
   them. Released by bdk_unsubscribe or bdk_release; the release callback follows the last event. */
BDK_EXPORT bdk_subscription_t bdk_contents_subscribe(bdk_contents_t, bdk_contents_event_cb,
                                                     void* ctx, bdk_release_cb);

#ifdef __cplusplus
}
#endif

#endif /* BDK_CONTENTS_H_ */
