import AppKit
import BDKTestSupport
import Foundation
import Testing

@testable import BDK

private let song = BDKMediaSession(
    title: "Song", artist: "Band", album: "Record",
    artwork: [
        .init(
            url: URL(string: "https://example.com/cover.png")!, type: "image/png",
            sizes: [CGSize(width: 512, height: 512)])
    ],
    playback: .playing,
    position: .init(
        duration: .seconds(240), elapsed: .milliseconds(12_500), rate: 1,
        asOf: Date(timeIntervalSince1970: 1_700_000_000)),
    actions: [.play, .pause, .stop, .seekTo])

extension BDKStubTests {
    @MainActor
    @Suite("Media session")
    struct MediaSessionTests {
        @Test func aPageWithNoMediaHasNoSession() async throws {
            try await withProfile { _, profile in
                let page = try profile.webContents.create()
                #expect(page.media.session == nil && page.media.artworkImage == nil)
                await expectError(.contents, "commandDisabled") { try page.media.perform(.play) }
                await expectError(.contents, "commandDisabled") {
                    try page.media.seek(to: .seconds(1))
                }
            }
        }

        @Test func theSessionRoundTripsAndChangesAreEvents() async throws {
            try await withProfile { runtime, profile in
                let page = try profile.webContents.create()
                let events = EventReader(page.events)
                try runtime.stub.setMediaSession(song, on: page)
                #expect(page.media.session == song)
                #expect(await events.next() == .mediaSessionChanged(song))
                try runtime.stub.setMediaSession(nil, on: page)
                #expect(page.media.session == nil)
                #expect(await events.next() == .mediaSessionChanged(nil))
            }
        }

        @Test func theApplicationAsksOnlyWhatTheSessionOffers() async throws {
            try await withProfile { runtime, profile in
                let page = try profile.webContents.create()
                try runtime.stub.setMediaSession(song, on: page)
                try page.media.perform(.pause)
                #expect(page.media.session?.playback == .paused)
                await expectError(.contents, "commandDisabled") {
                    try page.media.perform(.nextTrack)
                }
                await expectError(.broker, "invalidArguments") { try page.media.perform(.seekTo) }
                try page.media.seek(to: .seconds(42))
                #expect(page.media.session?.position?.elapsed == .seconds(42))
                try page.media.perform(.stop)
                #expect(page.media.session == nil)
                #expect(try runtime.stub.mediaRequests(of: page) == ["pause", "seekTo:42", "stop"])
            }
        }

        @Test func liveMediaHasNoDurationAndThePositionMovesOn() {
            let start = Date(timeIntervalSince1970: 100)
            let live = BDKMediaSession.Position(
                duration: nil, elapsed: .seconds(10), rate: 2, asOf: start)
            #expect(live.elapsed(at: start.addingTimeInterval(5)) == .seconds(20))
            let ending = BDKMediaSession.Position(
                duration: .seconds(12), elapsed: .seconds(10), rate: 1, asOf: start)
            #expect(ending.elapsed(at: start.addingTimeInterval(5)) == .seconds(12))
            let paused = BDKMediaSession.Position(
                duration: .seconds(60), elapsed: .seconds(10), rate: 0, asOf: start)
            #expect(paused.elapsed(at: start.addingTimeInterval(30)) == .seconds(10))
        }

        @Test func pictureInPictureIsTheSessionsToOffer() async throws {
            try await withProfile { runtime, profile in
                let page = try profile.webContents.create()
                await expectError(.contents, "commandDisabled") {
                    try page.media.enterPictureInPicture()
                }
                try runtime.stub.setMediaSession(song, on: page)  // sound only
                await expectError(.contents, "commandDisabled") {
                    try page.media.enterPictureInPicture()
                }
                let video = BDKMediaSession(
                    playback: .playing, hasVideo: true,
                    actions: [.pause, .enterPictureInPicture, .exitPictureInPicture])
                try runtime.stub.setMediaSession(video, on: page)
                #expect(page.media.session?.actions.contains(.enterPictureInPicture) == true)
                let events = EventReader(page.events)
                try page.media.enterPictureInPicture()
                #expect(page.isInPictureInPicture)
                let isWindow: (BDKWebContents.Event) -> Bool = {
                    if case .pictureInPictureChanged = $0 { true } else { false }
                }
                #expect(try await events.next(where: isWindow) == .pictureInPictureChanged(true))
                try page.media.exitPictureInPicture()
                #expect(!page.isInPictureInPicture)
                #expect(try await events.next(where: isWindow) == .pictureInPictureChanged(false))
            }
        }

        @Test func theArtworkIsBDKsFetch() async throws {
            try await withProfile { runtime, profile in
                let page = try profile.webContents.create()
                try runtime.stub.setMediaSession(song, on: page)
                let png = try #require(
                    NSImage(size: NSSize(width: 2, height: 2), flipped: false) { _ in true }
                        .tiffRepresentation.flatMap(NSBitmapImageRep.init(data:))?
                        .representation(using: .png, properties: [:]))
                try runtime.stub.setMediaArtwork(png, on: page)
                #expect(page.media.artworkImage != nil)
            }
        }
    }
}
