/* A page's media session (bdk_contents.h, swift-api.md 6.7): its JSON, the action names and
   MEDIA_SESSION_CHANGED (the ABI functions are in core_host.cc). What the session holds and
   what an action does are the backend's (Backend::MediaSession, MediaPerform, MediaSeek), so the
   stub and the engine give the same JSON and refuse the same calls. Platform-neutral C++23. */
#include <array>
#include <charconv>
#include <cmath>
#include <utility>

#include "core_internal.h"

namespace bdkcore {
namespace {

constexpr std::array<std::pair<uint32_t, const char*>, 11> kActions = {{
    {BDK_MEDIA_ACTION_PLAY, "play"},
    {BDK_MEDIA_ACTION_PAUSE, "pause"},
    {BDK_MEDIA_ACTION_STOP, "stop"},
    {BDK_MEDIA_ACTION_PREVIOUS_TRACK, "previousTrack"},
    {BDK_MEDIA_ACTION_NEXT_TRACK, "nextTrack"},
    {BDK_MEDIA_ACTION_SEEK_BACKWARD, "seekBackward"},
    {BDK_MEDIA_ACTION_SEEK_FORWARD, "seekForward"},
    {BDK_MEDIA_ACTION_SEEK_TO, "seekTo"},
    {BDK_MEDIA_ACTION_SKIP_AD, "skipAd"},
    {BDK_MEDIA_ACTION_ENTER_PICTURE_IN_PICTURE, "enterPictureInPicture"},
    {BDK_MEDIA_ACTION_EXIT_PICTURE_IN_PICTURE, "exitPictureInPicture"},
}};

/* The shortest text that reads back as the same double. Not finite: 0. */
std::string number(double value) {
    if (!std::isfinite(value))
        return "0";
    std::array<char, 32> text{};
    auto [end, ec] = std::to_chars(text.data(), text.data() + text.size(), value);
    return ec == std::errc() ? std::string(text.data(), end) : std::string("0");
}

std::string quoted(const std::string& s) {
    return "\"" + json_escape(s) + "\"";
}

} // namespace

std::string media_session_json(const MediaSessionState& s) {
    std::string json = "{";
    for (auto [key, value] : {std::pair<const char*, const std::string*>{"title", &s.title},
                              {"artist", &s.artist},
                              {"album", &s.album}}) {
        if (!value->empty())
            json += quoted(key) + ":" + quoted(*value) + ",";
    }
    json += "\"artwork\":[";
    for (size_t i = 0; i < s.artwork.size(); ++i) {
        const MediaArtwork& a = s.artwork[i];
        json += (i ? ",{\"url\":" : "{\"url\":") + quoted(a.url);
        if (!a.type.empty())
            json += ",\"type\":" + quoted(a.type);
        json += ",\"sizes\":[";
        for (size_t k = 0; k < a.sizes.size(); ++k) {
            json += (k ? ",{\"width\":" : "{\"width\":") + std::to_string(a.sizes[k].first) +
                    ",\"height\":" + std::to_string(a.sizes[k].second) + "}";
        }
        json += "]}";
    }
    json += std::string("],\"playback\":") + (s.playing ? "\"playing\"" : "\"paused\"");
    json += ",\"position\":";
    if (s.has_position) {
        json += std::string("{\"duration\":") + (s.duration < 0 ? "null" : number(s.duration)) +
                ",\"elapsed\":" + number(s.elapsed) + ",\"rate\":" + number(s.rate) +
                ",\"updatedAt\":" + std::to_string(s.updated_at_ms) + "}";
    } else {
        json += "null";
    }
    json += std::string(",\"hasVideo\":") + (s.has_video ? "true" : "false") + ",\"actions\":[";
    bool first = true;
    for (auto [flag, name] : kActions) {
        if (s.actions & flag) {
            json += (first ? "" : ",") + quoted(name);
            first = false;
        }
    }
    return json + "]}";
}

const char* media_action_name(uint32_t action) {
    for (auto [flag, name] : kActions) {
        if (flag == action)
            return name;
    }
    return nullptr;
}

void emit_media_session_changed(const std::shared_ptr<Contents>& c) {
    MediaSessionState state;
    const std::string detail =
        backend().MediaSession(*c, &state) ? media_session_json(state) : std::string("null");
    emit_contents_event(c, BDK_CONTENTS_EVENT_MEDIA_SESSION_CHANGED, "", detail, 0, 0);
}

} // namespace bdkcore
