import CBDK
import Foundation

/// A page's media session (`page.media.session`): what is playing, as the page's players and its
/// Media Session API describe it, and what the page lets the application do with it. It is
/// Chromium's session for the page; `.mediaSessionChanged` reports each change.
public struct BDKMediaSession: Sendable, Equatable {
    /// An image the page offers for the session. BDK fetches one through the page for
    /// `page.media.artworkImage`; the application does not fetch these URLs itself.
    public struct Artwork: Sendable, Equatable {
        public var url: URL
        /// The MIME type the page gave, nil when it gave none.
        public var type: String?
        public var sizes: [CGSize]

        public init(url: URL, type: String? = nil, sizes: [CGSize] = []) {
            self.url = url
            self.type = type
            self.sizes = sizes
        }
    }

    public enum Playback: String, Sendable, Equatable {
        case playing, paused
    }

    /// Where playback was when it was measured.
    public struct Position: Sendable, Equatable {
        /// Nil for live media, which has no end.
        public var duration: Duration?
        /// The position at `asOf`.
        public var elapsed: Duration
        /// 1 is normal speed; 0 while paused.
        public var rate: Double
        public var asOf: Date

        public init(duration: Duration?, elapsed: Duration, rate: Double, asOf: Date) {
            self.duration = duration
            self.elapsed = elapsed
            self.rate = rate
            self.asOf = asOf
        }

        /// The position at `date`, moved on from `elapsed` at `rate` and kept within the media.
        public func elapsed(at date: Date = Date()) -> Duration {
            let seconds = Self.seconds(elapsed) + date.timeIntervalSince(asOf) * rate
            let bounded = min(max(seconds, 0), duration.map(Self.seconds) ?? .infinity)
            return .milliseconds(Int64((bounded * 1000).rounded()))
        }

        static func seconds(_ duration: Duration) -> Double {
            Double(duration.components.seconds) + Double(duration.components.attoseconds) / 1e18
        }
    }

    /// What the application can ask of the session (`page.media.perform(_:)`, `seek(to:)`).
    public enum Action: String, Sendable, Hashable, CaseIterable {
        case play, pause, stop, previousTrack, nextTrack, seekBackward, seekForward
        /// A move to a position: `page.media.seek(to:)`.
        case seekTo
        case skipAd
        /// Open the session's video in a picture-in-picture window:
        /// `page.media.enterPictureInPicture()`.
        case enterPictureInPicture
        case exitPictureInPicture

        var abiValue: UInt32 {
            switch self {
            case .play: BDK_MEDIA_ACTION_PLAY
            case .pause: BDK_MEDIA_ACTION_PAUSE
            case .stop: BDK_MEDIA_ACTION_STOP
            case .previousTrack: BDK_MEDIA_ACTION_PREVIOUS_TRACK
            case .nextTrack: BDK_MEDIA_ACTION_NEXT_TRACK
            case .seekBackward: BDK_MEDIA_ACTION_SEEK_BACKWARD
            case .seekForward: BDK_MEDIA_ACTION_SEEK_FORWARD
            case .seekTo: BDK_MEDIA_ACTION_SEEK_TO
            case .skipAd: BDK_MEDIA_ACTION_SKIP_AD
            case .enterPictureInPicture: BDK_MEDIA_ACTION_ENTER_PICTURE_IN_PICTURE
            case .exitPictureInPicture: BDK_MEDIA_ACTION_EXIT_PICTURE_IN_PICTURE
            }
        }
    }

    public var title: String?
    public var artist: String?
    public var album: String?
    public var artwork: [Artwork]
    public var playback: Playback
    public var position: Position?
    /// A video plays in the session, not only sound.
    public var hasVideo: Bool
    /// What the session offers now.
    public var actions: Set<Action>

    public init(
        title: String? = nil, artist: String? = nil, album: String? = nil,
        artwork: [Artwork] = [], playback: Playback, position: Position? = nil,
        hasVideo: Bool = false, actions: Set<Action> = []
    ) {
        self.title = title
        self.artist = artist
        self.album = album
        self.artwork = artwork
        self.playback = playback
        self.position = position
        self.hasVideo = hasVideo
        self.actions = actions
    }
}

// MARK: - The ABI's JSON

extension BDKMediaSession {
    private struct Wire: Codable {
        struct Size: Codable {
            var width: Double
            var height: Double
        }
        struct Image: Codable {
            var url: String
            var type: String?
            var sizes: [Size]?
        }
        struct Place: Codable {
            var duration: Double?
            var elapsed: Double
            var rate: Double
            var updatedAt: Double

            func encode(to encoder: Encoder) throws {
                var container = encoder.container(keyedBy: CodingKeys.self)
                try container.encode(duration, forKey: .duration)  // null for live media
                try container.encode(elapsed, forKey: .elapsed)
                try container.encode(rate, forKey: .rate)
                try container.encode(updatedAt, forKey: .updatedAt)
            }
        }
        var title: String?
        var artist: String?
        var album: String?
        var artwork: [Image]?
        var playback: String
        var position: Place?
        var hasVideo: Bool?
        var actions: [String]?
    }

    /// The session in the JSON of `bdk_contents_media_session`; nil for `null` or what does not
    /// decode.
    package init?(json: String) {
        guard let wire = try? JSONDecoder().decode(Wire.self, from: Data(json.utf8)),
            let playback = Playback(rawValue: wire.playback)
        else { return nil }
        self.init(
            title: wire.title, artist: wire.artist, album: wire.album,
            artwork: (wire.artwork ?? []).compactMap { image in
                URL(string: image.url).map {
                    Artwork(
                        url: $0, type: image.type,
                        sizes: (image.sizes ?? []).map {
                            CGSize(width: $0.width, height: $0.height)
                        }
                    )
                }
            },
            playback: playback,
            position: wire.position.map {
                Position(
                    duration: $0.duration.map(Self.duration(seconds:)),
                    elapsed: Self.duration(seconds: $0.elapsed), rate: $0.rate,
                    asOf: Date(timeIntervalSince1970: $0.updatedAt / 1000))
            },
            hasVideo: wire.hasVideo ?? false,
            actions: Set((wire.actions ?? []).compactMap(Action.init(rawValue:))))
    }

    /// The session as that JSON (what the stub's page is told to play).
    package var jsonString: String {
        let wire = Wire(
            title: title, artist: artist, album: album,
            artwork: artwork.map { image in
                Wire.Image(
                    url: image.url.absoluteString, type: image.type,
                    sizes: image.sizes.map { Wire.Size(width: $0.width, height: $0.height) })
            },
            playback: playback.rawValue,
            position: position.map {
                Wire.Place(
                    duration: $0.duration.map(Position.seconds),
                    elapsed: Position.seconds($0.elapsed), rate: $0.rate,
                    updatedAt: ($0.asOf.timeIntervalSince1970 * 1000).rounded())
            },
            hasVideo: hasVideo,
            actions: Action.allCases.filter(actions.contains).map(\.rawValue))
        let data = (try? JSONEncoder().encode(wire)) ?? Data("null".utf8)
        return String(decoding: data, as: UTF8.self)
    }

    private static func duration(seconds: Double) -> Duration {
        .milliseconds(Int64((seconds * 1000).rounded()))
    }
}
