// Copyright 2026 The BDK Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BDK_ENGINE_MEDIA_SESSION_H_
#define BDK_ENGINE_MEDIA_SESSION_H_

#include <optional>
#include <set>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "bdk/core/runtime/core_internal.h"
#include "content/public/browser/media_player_id.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "services/media_session/public/cpp/media_image.h"
#include "services/media_session/public/cpp/media_metadata.h"
#include "services/media_session/public/cpp/media_position.h"
#include "services/media_session/public/mojom/media_session.mojom.h"
#include "url/gurl.h"

class SkBitmap;

namespace content {
class WebContents;
}

namespace bdk {

class EngineContents;

// Reads "ui.picture_in_picture_size" from the resolved configuration and sets
// the share of the screen a video's picture-in-picture window first opens at
// (patch bdk-let-an-embedder-size-a-video-s-picture-in-picture-window). Called
// when the runtime starts, before any window opens.
void SetPictureInPictureRuntimeInfo(const std::string& resolved_json);

// A page's media session (bdk_contents_media_session, swift-api.md 6.7):
// Chromium's MediaSession of the page's WebContents, observed as Chrome's
// global media controls observe it. It keeps what the session last reported,
// reports each change as MEDIA_SESSION_CHANGED, fetches the artwork through
// the session (GetMediaImageBitmap: the page's own network context, so the
// application never fetches it) and asks the session for the application's
// actions. Owned by the page; it follows the page's WebContents.
class PageMediaSession : public media_session::mojom::MediaSessionObserver {
 public:
  explicit PageMediaSession(EngineContents& page);
  PageMediaSession(const PageMediaSession&) = delete;
  PageMediaSession& operator=(const PageMediaSession&) = delete;
  ~PageMediaSession() override;

  // Observes the session of `contents`, the page's WebContents now.
  void Attach(content::WebContents* contents);

  // False while the page has no session: none, or Chromium's is inactive. A
  // muted page that is still playing keeps the session it had (Chromium takes
  // a muted page's players out of its session, so that they take no audio
  // focus): its metadata and position, playing, and no actions, since the
  // session has no players to ask; unmuting gives them back.
  bool State(bdkcore::MediaSessionState* state) const;
  // A player of the page started or stopped playing, or the page was muted or
  // unmuted (the observer's MediaStartedPlaying, MediaStoppedPlaying and
  // DidUpdateAudioMutingState).
  void NotePlayer(const content::MediaPlayerId& id, bool playing);
  void NoteMuted();
  const std::string& artwork_png() const { return artwork_png_; }
  // One BDK_MEDIA_ACTION_* (the core checked the session offers it).
  void Perform(uint32_t action);
  void Seek(double seconds);

  // media_session::mojom::MediaSessionObserver:
  void MediaSessionInfoChanged(
      media_session::mojom::MediaSessionInfoPtr info) override;
  void MediaSessionMetadataChanged(
      const std::optional<media_session::MediaMetadata>& metadata) override;
  void MediaSessionActionsChanged(
      const std::vector<media_session::mojom::MediaSessionAction>& actions)
      override;
  void MediaSessionImagesChanged(
      const base::flat_map<media_session::mojom::MediaSessionImageType,
                           std::vector<media_session::MediaImage>>& images)
      override;
  void MediaSessionPositionChanged(
      const std::optional<media_session::MediaPosition>& position) override;

 private:
  void Changed();
  // The session as Chromium reports it now; false while it has none.
  bool Live(bdkcore::MediaSessionState* state) const;
  void FetchArtwork();
  void OnArtwork(GURL url, const SkBitmap& bitmap);

  raw_ref<EngineContents> page_;
  raw_ptr<content::WebContents> contents_ = nullptr;
  mojo::Receiver<media_session::mojom::MediaSessionObserver> receiver_{this};
  media_session::mojom::MediaSessionInfoPtr info_;
  std::optional<media_session::MediaMetadata> metadata_;
  std::vector<media_session::mojom::MediaSessionAction> actions_;
  std::vector<media_session::MediaImage> artwork_;
  std::optional<media_session::MediaPosition> position_;
  // The players playing now (muted ones included), and the session Live last
  // gave, kept for a muted page.
  std::set<content::MediaPlayerId> playing_;
  std::optional<bdkcore::MediaSessionState> last_live_;
  // When position_ was measured, on the wall clock.
  base::Time position_at_;
  // The artwork fetched, and the image it came from.
  std::string artwork_png_;
  GURL artwork_url_;
  // The image being fetched, so that a repeated report does not fetch again.
  GURL fetching_url_;
  // The session's JSON as last reported, so a call that changes nothing the
  // application sees reports nothing.
  std::string reported_ = "null";
  base::WeakPtrFactory<PageMediaSession> weak_factory_{this};
};

}  // namespace bdk

#endif  // BDK_ENGINE_MEDIA_SESSION_H_
