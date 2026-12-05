// Copyright 2026 The BDK Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "bdk/engine/media_session.h"

#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "bdk/engine/engine_contents.h"
#include "bdk/engine/json_util.h"
#include "chrome/browser/ui/views/overlay/embedder_picture_in_picture_size.h"
#include "content/public/browser/media_session.h"
#include "content/public/browser/web_contents.h"
#include "services/media_session/public/mojom/constants.mojom.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/codec/png_codec.h"

namespace bdk {

namespace {

using media_session::mojom::MediaSessionAction;

// What the application may ask of a session, as BDK_MEDIA_ACTION_*. Chromium's
// other actions (the camera and microphone of a call, slides, automatic
// picture-in-picture) are not offered through this table.
constexpr std::pair<MediaSessionAction, uint32_t> kActions[] = {
    {MediaSessionAction::kPlay, BDK_MEDIA_ACTION_PLAY},
    {MediaSessionAction::kPause, BDK_MEDIA_ACTION_PAUSE},
    {MediaSessionAction::kStop, BDK_MEDIA_ACTION_STOP},
    {MediaSessionAction::kPreviousTrack, BDK_MEDIA_ACTION_PREVIOUS_TRACK},
    {MediaSessionAction::kNextTrack, BDK_MEDIA_ACTION_NEXT_TRACK},
    {MediaSessionAction::kSeekBackward, BDK_MEDIA_ACTION_SEEK_BACKWARD},
    {MediaSessionAction::kSeekForward, BDK_MEDIA_ACTION_SEEK_FORWARD},
    {MediaSessionAction::kSeekTo, BDK_MEDIA_ACTION_SEEK_TO},
    {MediaSessionAction::kSkipAd, BDK_MEDIA_ACTION_SKIP_AD},
    {MediaSessionAction::kEnterPictureInPicture,
     BDK_MEDIA_ACTION_ENTER_PICTURE_IN_PICTURE},
    {MediaSessionAction::kExitPictureInPicture,
     BDK_MEDIA_ACTION_EXIT_PICTURE_IN_PICTURE},
};

// The artwork BDK fetches: Chrome's global media controls ask for the same.
constexpr int kArtworkMinimumPx = 114;
constexpr int kArtworkDesiredPx = 512;

}  // namespace

void SetPictureInPictureRuntimeInfo(const std::string& resolved_json) {
  std::optional<base::DictValue> resolved = ParseJsonDict(resolved_json);
  if (!resolved) {
    return;
  }
  if (std::optional<double> share =
          resolved->FindDoubleByDottedPath("ui.picture_in_picture_size")) {
    embedder_picture_in_picture_size::SetInitialShare(*share);
  }
}

PageMediaSession::PageMediaSession(EngineContents& page) : page_(page) {}

PageMediaSession::~PageMediaSession() = default;

void PageMediaSession::Attach(content::WebContents* contents) {
  if (contents == contents_) {
    return;
  }
  contents_ = contents;
  receiver_.reset();
  // The new session reports everything again as soon as it is observed.
  info_.reset();
  playing_.clear();
  last_live_.reset();
  metadata_.reset();
  actions_.clear();
  artwork_.clear();
  position_.reset();
  artwork_png_.clear();
  artwork_url_ = GURL();
  fetching_url_ = GURL();
  if (contents_) {
    content::MediaSession::Get(contents_)->AddObserver(
        receiver_.BindNewPipeAndPassRemote());
  }
}

bool PageMediaSession::State(bdkcore::MediaSessionState* state) const {
  if (Live(state)) {
    return true;
  }
  if (!last_live_ || !contents_ || !contents_->IsAudioMuted() ||
      playing_.empty()) {
    return false;
  }
  *state = *last_live_;
  state->playing = true;
  state->actions = 0;
  return true;
}

void PageMediaSession::NotePlayer(const content::MediaPlayerId& id,
                                  bool playing) {
  if (playing) {
    playing_.insert(id);
  } else {
    playing_.erase(id);
  }
  Changed();
}

void PageMediaSession::NoteMuted() {
  Changed();
}

bool PageMediaSession::Live(bdkcore::MediaSessionState* state) const {
  if (!info_ ||
      info_->state ==
          media_session::mojom::MediaSessionInfo::SessionState::kInactive) {
    return false;
  }
  bdkcore::MediaSessionState s;
  if (metadata_) {
    s.title = base::UTF16ToUTF8(metadata_->title);
    s.artist = base::UTF16ToUTF8(metadata_->artist);
    s.album = base::UTF16ToUTF8(metadata_->album);
  }
  for (const media_session::MediaImage& image : artwork_) {
    bdkcore::MediaArtwork artwork{
        image.src.spec(), base::UTF16ToUTF8(image.type), {}};
    for (const gfx::Size& size : image.sizes) {
      artwork.sizes.emplace_back(size.width(), size.height());
    }
    s.artwork.push_back(std::move(artwork));
  }
  s.playing = info_->playback_state ==
              media_session::mojom::MediaPlaybackState::kPlaying;
  if (position_) {
    s.has_position = true;
    s.duration = position_->duration().is_max()
                     ? -1
                     : position_->duration().InSecondsF();
    s.elapsed = position_->GetPositionAtTime(position_->last_updated_time())
                    .InSecondsF();
    s.rate = position_->playback_rate();
    s.updated_at_ms = position_at_.InMillisecondsSinceUnixEpoch();
  }
  if (info_->audio_video_states) {
    s.has_video = std::ranges::any_of(
        *info_->audio_video_states,
        [](media_session::mojom::MediaAudioVideoState av) {
          return av ==
                     media_session::mojom::MediaAudioVideoState::kAudioVideo ||
                 av == media_session::mojom::MediaAudioVideoState::kVideoOnly;
        });
  }
  for (auto [action, flag] : kActions) {
    if (std::ranges::contains(actions_, action)) {
      s.actions |= flag;
    }
  }
  *state = std::move(s);
  return true;
}

void PageMediaSession::Perform(uint32_t action) {
  if (!contents_) {
    return;
  }
  content::MediaSession* session = content::MediaSession::Get(contents_);
  const base::TimeDelta step =
      base::Seconds(media_session::mojom::kDefaultSeekTimeSeconds);
  using SuspendType = content::MediaSession::SuspendType;
  switch (action) {
    case BDK_MEDIA_ACTION_PLAY:
      session->Resume(SuspendType::kUI);
      break;
    case BDK_MEDIA_ACTION_PAUSE:
      session->Suspend(SuspendType::kUI);
      break;
    case BDK_MEDIA_ACTION_STOP:
      session->Stop(SuspendType::kUI);
      break;
    case BDK_MEDIA_ACTION_PREVIOUS_TRACK:
      session->PreviousTrack();
      break;
    case BDK_MEDIA_ACTION_NEXT_TRACK:
      session->NextTrack();
      break;
    case BDK_MEDIA_ACTION_SEEK_BACKWARD:
      session->Seek(-step);
      break;
    case BDK_MEDIA_ACTION_SEEK_FORWARD:
      session->Seek(step);
      break;
    case BDK_MEDIA_ACTION_SKIP_AD:
      session->SkipAd();
      break;
    // The page's player asks the page's delegate, which opens Chrome's
    // picture-in-picture window (EngineContents::EnterPictureInPicture).
    case BDK_MEDIA_ACTION_ENTER_PICTURE_IN_PICTURE:
      session->EnterPictureInPicture();
      break;
    case BDK_MEDIA_ACTION_EXIT_PICTURE_IN_PICTURE:
      session->ExitPictureInPicture();
      break;
    default:
      break;
  }
}

void PageMediaSession::Seek(double seconds) {
  if (contents_) {
    content::MediaSession::Get(contents_)->SeekTo(base::Seconds(seconds));
  }
}

void PageMediaSession::MediaSessionInfoChanged(
    media_session::mojom::MediaSessionInfoPtr info) {
  info_ = std::move(info);
  Changed();
}

void PageMediaSession::MediaSessionMetadataChanged(
    const std::optional<media_session::MediaMetadata>& metadata) {
  metadata_ = metadata;
  Changed();
}

void PageMediaSession::MediaSessionActionsChanged(
    const std::vector<MediaSessionAction>& actions) {
  actions_ = actions;
  Changed();
}

void PageMediaSession::MediaSessionImagesChanged(
    const base::flat_map<media_session::mojom::MediaSessionImageType,
                         std::vector<media_session::MediaImage>>& images) {
  auto it = images.find(media_session::mojom::MediaSessionImageType::kArtwork);
  artwork_ = it == images.end() ? std::vector<media_session::MediaImage>()
                                : it->second;
  FetchArtwork();
  Changed();
}

void PageMediaSession::MediaSessionPositionChanged(
    const std::optional<media_session::MediaPosition>& position) {
  position_ = position;
  if (position_) {
    position_at_ = base::Time::Now() -
                   (base::TimeTicks::Now() - position_->last_updated_time());
  }
  Changed();
}

void PageMediaSession::Changed() {
  bdkcore::MediaSessionState live;
  if (Live(&live)) {
    last_live_ = live;
  } else if (playing_.empty()) {
    last_live_.reset();  // the media ended: nothing to keep
  }
  bdkcore::MediaSessionState state;
  std::string json =
      State(&state) ? bdkcore::media_session_json(state) : std::string("null");
  // The artwork is not in the JSON: its arrival is a change too.
  json += artwork_png_.empty() ? "" : " " + artwork_url_.spec();
  if (json == reported_) {
    return;
  }
  reported_ = std::move(json);
  if (std::shared_ptr<bdkcore::Contents> c = page_->Core()) {
    bdkcore::emit_media_session_changed(c);
  }
}

void PageMediaSession::FetchArtwork() {
  if (artwork_.empty()) {
    artwork_png_.clear();
    artwork_url_ = GURL();
    return;
  }
  // The first image the page listed, as Chrome's controls take it; the
  // session scales it to the size asked for.
  const media_session::MediaImage& image = artwork_.front();
  if (image.src == artwork_url_ || image.src == fetching_url_ || !contents_) {
    return;
  }
  fetching_url_ = image.src;
  // The old cover is not this track's: none until the new one arrives.
  artwork_png_.clear();
  artwork_url_ = GURL();
  content::MediaSession::Get(contents_)->GetMediaImageBitmap(
      image, kArtworkMinimumPx, kArtworkDesiredPx,
      base::BindOnce(&PageMediaSession::OnArtwork, weak_factory_.GetWeakPtr(),
                     image.src));
}

void PageMediaSession::OnArtwork(GURL url, const SkBitmap& bitmap) {
  if (url == fetching_url_) {
    fetching_url_ = GURL();
  }
  // A later image replaced this one while it was fetched.
  if (artwork_.empty() || artwork_.front().src != url) {
    return;
  }
  std::optional<std::vector<uint8_t>> png =
      bitmap.drawsNothing()
          ? std::nullopt
          : gfx::PNGCodec::EncodeBGRASkBitmap(bitmap,
                                              /*discard_transparency=*/false);
  artwork_url_ = url;
  artwork_png_ = png ? std::string(png->begin(), png->end()) : std::string();
  Changed();
}

}  // namespace bdk
