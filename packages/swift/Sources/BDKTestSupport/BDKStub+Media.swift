import BDK
import CBDKStub
import Foundation

// MARK: - Media session

extension BDKStub {
    /// Acts as the page's players and its Media Session API: `page.media.session` becomes
    /// `session` (nil: the page stops having media), with `.mediaSessionChanged`. The stub's page
    /// answers `.play` and `.pause` by changing its playback, `.stop` by ending the session and a
    /// seek by moving the position; `mediaRequests(of:)` lists everything asked of it.
    public func setMediaSession(_ session: BDKMediaSession?, on page: BDKWebContents) throws {
        try check(
            withBDKStrings([session?.jsonString ?? "null"]) {
                bdk_stub_set_media_session(page.handle, $0[0])
            })
    }

    /// The artwork BDK would have fetched for the session, as PNG (empty: none).
    public func setMediaArtwork(_ png: Data, on page: BDKWebContents) throws {
        try check(
            png.withUnsafeBytes { raw in
                bdk_stub_set_media_artwork(
                    page.handle,
                    bdk_bytes_t(data: raw.bindMemory(to: UInt8.self).baseAddress, length: raw.count)
                )
            })
    }

    /// What the application asked of the page's session, in order: action names, and
    /// `seekTo:<seconds>` for a seek.
    public func mediaRequests(of page: BDKWebContents) throws -> [String] {
        var buffer = [CChar](repeating: 0, count: 4096)
        try check(bdk_stub_media_requests(page.handle, &buffer, buffer.count))
        let text = String(
            decoding: buffer.prefix { $0 != 0 }.map { UInt8(bitPattern: $0) }, as: UTF8.self)
        return text.isEmpty ? [] : text.split(separator: ",").map(String.init)
    }
}
