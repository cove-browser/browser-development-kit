import BDK
import CBDKStub
import Foundation

// MARK: - Page state

extension BDKStub {
    /// Acts as the page changing what Chromium reports about it. Each value given that changes the
    /// page's state emits its event (`.audioChanged`, `.fullscreenChanged`,
    /// `.pictureInPictureChanged`); a value left nil keeps the state as it is.
    public func setPageState(
        of page: BDKWebContents, isAudible: Bool? = nil, isFullscreen: Bool? = nil,
        isInPictureInPicture: Bool? = nil
    ) throws {
        var members: [String: BDKJSValue] = [:]
        if let isAudible { members["audible"] = .bool(isAudible) }
        if let isFullscreen { members["fullscreen"] = .bool(isFullscreen) }
        if let isInPictureInPicture { members["pictureInPicture"] = .bool(isInPictureInPicture) }
        try setPageState(of: page, json: BDKJSValue.object(members).jsonString)
    }

    /// Acts as the page declaring a theme color and painting a background (nil: none), which
    /// `page.themeColor` and `page.backgroundColor` then report, with one `.colorsChanged`.
    public func setColors(
        of page: BDKWebContents, theme: BDKColor?, background: BDKColor?
    ) throws {
        func value(_ color: BDKColor?) -> BDKJSValue { color.map { .string($0.hex) } ?? .null }
        try setPageState(
            of: page,
            json: BDKJSValue.object([
                "themeColor": value(theme), "backgroundColor": value(background),
            ]).jsonString)
    }

    /// Acts as the pointer moving over a link of the page (nil: leaving it): `.hoveredLinkChanged`.
    public func hoverLink(_ url: URL?, on page: BDKWebContents) throws {
        let link: BDKJSValue = url.map { .string($0.absoluteString) } ?? .null
        try setPageState(of: page, json: BDKJSValue.object(["hoveredLink": link]).jsonString)
    }

    /// Acts as the page's favicon loading: `url` and its PNG bytes, which `page.favicon` then
    /// reports, with `.faviconChanged`. Nil clears it. In a persistent profile the icon is also
    /// stored for the page's URL, where `profile.favicons.get(for:)` finds it.
    public func setFavicon(_ url: URL?, png: Data = Data(), on page: BDKWebContents) throws {
        try check(
            withBDKStrings([url?.absoluteString ?? ""]) { strings in
                png.withUnsafeBytes { raw in
                    bdk_stub_set_favicon(
                        page.handle, strings[0],
                        bdk_bytes_t(
                            data: raw.bindMemory(to: UInt8.self).baseAddress, length: raw.count))
                }
            })
    }

    func setPageState(of page: BDKWebContents, json: String) throws {
        try check(withBDKStrings([json]) { bdk_stub_set_page_state(page.handle, $0[0]) })
    }
}

// MARK: - Certificates

extension BDKStub {
    /// Scripts the certificate of every later document at `url` (https), which
    /// `page.certificate` then reports once one commits there.
    public func scriptCertificate(_ certificate: BDKWebContents.Certificate, for url: URL) throws {
        let encoder = JSONEncoder()
        encoder.dateEncodingStrategy = .millisecondsSince1970
        let json = String(decoding: try encoder.encode(certificate), as: UTF8.self)
        let handle = try runtime.liveHandle()
        try check(
            withBDKStrings([url.absoluteString, json]) {
                bdk_stub_script_certificate(handle, $0[0], $0[1])
            })
    }

    /// Acts as the user allowing a certificate error for the page's host in its profile.
    public func allowCertificateError(on page: BDKWebContents) throws {
        try check(bdk_stub_allow_certificate_error(page.handle))
    }
}
