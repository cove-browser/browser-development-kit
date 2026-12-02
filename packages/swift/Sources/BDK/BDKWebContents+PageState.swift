import CBDK
import Foundation

extension BDKWebContents {
    /// What an address field may show now (`State.displayURL`), or the last value read once the
    /// page is gone.
    public var displayURL: URL? { current.displayURL }
    public var isFullscreen: Bool { current.isFullscreen }
    public var isInPictureInPicture: Bool { current.isInPictureInPicture }
    /// The page's theme color (`State.themeColor`): for chrome that takes on the page's color,
    /// with `backgroundColor` where the page declares none. `.colorsChanged` reports both.
    public var themeColor: BDKColor? { current.themeColor }
    public var backgroundColor: BDKColor? { current.backgroundColor }

    /// The page's favicon: the icon it declared, as Chromium loaded it (BDK never fetches one for
    /// the application). Nil when it has none, or once the page is gone.
    public var favicon: BDKFavicon? {
        guard let handle = try? liveHandle(), let url = current.faviconURL else { return nil }
        var buffer: bdk_buffer_t = 0
        do {
            try abiCall(.contents) { bdk_contents_favicon(handle, &buffer, $0) }
        } catch {
            return nil
        }
        let data = takeBuffer(buffer)
        return data.isEmpty ? nil : BDKFavicon(url: url, data: data)
    }
}

extension BDKWebContents {
    /// The certificate of the page's committed document (swift-api.md 6.2's certificate summary;
    /// `security` is the level).
    public struct Certificate: Sendable, Equatable, Identifiable, Codable {
        /// The SHA-256 fingerprint of the chain, upper-case hex.
        public var id: String
        public var subject: String
        public var issuer: String
        public var validFrom: Date
        public var validUntil: Date
        /// Upper-case hex.
        public var serialNumber: String
        /// The subject alternative names that are DNS names.
        public var dnsNames: [String]

        public init(
            id: String, subject: String, issuer: String, validFrom: Date, validUntil: Date,
            serialNumber: String, dnsNames: [String]
        ) {
            self.id = id
            self.subject = subject
            self.issuer = issuer
            self.validFrom = validFrom
            self.validUntil = validUntil
            self.serialNumber = serialNumber
            self.dnsNames = dnsNames
        }
    }

    private struct CertificateState: Decodable {
        var certificate: Certificate?
        var hasException: Bool
    }

    private var certificateState: CertificateState? {
        guard let handle = try? liveHandle() else { return nil }
        var buffer: bdk_buffer_t = 0
        do {
            try abiCall(.contents) { bdk_contents_certificate(handle, &buffer, $0) }
        } catch {
            return nil
        }
        let decoder = JSONDecoder()
        decoder.dateDecodingStrategy = .millisecondsSince1970
        return try? decoder.decode(CertificateState.self, from: takeBuffer(buffer))
    }

    /// The certificate of the committed document: nil when it has none (not https, an internal
    /// page, nothing committed) or once the page is gone. It changes with each commit.
    public var certificate: Certificate? { certificateState?.certificate }

    /// Whether the user allowed a certificate error for the page's host in this profile
    /// (proceeded through a certificate interstitial), for a "not secure" badge.
    public var hasCertificateException: Bool { certificateState?.hasException ?? false }
}
