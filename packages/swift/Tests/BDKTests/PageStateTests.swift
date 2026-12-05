import BDKTestSupport
import Foundation
import Testing

@testable import BDK

private let page1 = URL(string: "https://example.com/a")!
private let page2 = URL(string: "https://example.com/b")!
private let icon = URL(string: "https://example.com/a.ico")!

/// One transparent pixel.
private let png = Data([
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1f, 0x15, 0xc4,
    0x89, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0x00, 0x01, 0x00, 0x00,
    0x05, 0x00, 0x01, 0x0d, 0x0a, 0x2d, 0xb4, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae,
    0x42, 0x60, 0x82,
])

extension BDKStubTests {
    @MainActor
    @Suite("Page state")
    struct PageStateTests {
        @Test func aNewPageHasNoFaviconAndIsNotFullscreen() async throws {
            try await withProfile { _, profile in
                let page = try profile.webContents.create()
                let state = try page.state()
                #expect(state.displayURL?.absoluteString == "about:blank")
                #expect(state.faviconURL == nil && page.favicon == nil)
                #expect(!page.isFullscreen && !page.isInPictureInPicture)
            }
        }

        @Test func theDisplayURLShowsAnApplicationNavigationAtOnce() async throws {
            try await withProfile { runtime, profile in
                let page = try profile.webContents.create()
                let events = EventReader(page.events)
                let load = await runtime.stub.withAutomaticPumpingPaused {
                    let load = Task { @MainActor in try await page.navigate(to: page1) }
                    while !page.isLoading { await Task.yield() }
                    #expect(page.url?.absoluteString == "about:blank")
                    #expect(page.displayURL == page1)
                    return load
                }
                _ = try await load.value
                let pending = try await events.next {
                    if case .urlChanged = $0 { true } else { false }
                }
                #expect(pending == .urlChanged(url: URL(string: "about:blank"), displayURL: page1))
                let committed = try await events.next {
                    if case .urlChanged = $0 { true } else { false }
                }
                #expect(committed == .urlChanged(url: page1, displayURL: page1))
                #expect(page.url == page1 && page.displayURL == page1)
            }
        }

        @Test func audioFullscreenAndPictureInPictureReportTheirChanges() async throws {
            try await withProfile { runtime, profile in
                let page = try profile.webContents.create()
                let events = EventReader(page.events)
                try runtime.stub.setPageState(of: page, isAudible: true, isFullscreen: true)
                #expect(page.isAudible && page.isFullscreen)
                try page.setMuted(true)
                try runtime.stub.setPageState(of: page, isInPictureInPicture: true)
                #expect(page.isInPictureInPicture)
                var seen: [BDKWebContents.Event] = []
                while seen.count < 4, let event = await events.next() { seen.append(event) }
                #expect(seen.contains(.audioChanged(isAudible: true, isMuted: false)))
                #expect(seen.contains(.fullscreenChanged(true)))
                #expect(seen.contains(.audioChanged(isAudible: true, isMuted: true)))
                #expect(seen.last == .pictureInPictureChanged(true))
            }
        }

        @Test func thePageColorsAreStateWithTheirEvent() async throws {
            try await withProfile { runtime, profile in
                let page = try profile.webContents.create()
                #expect(page.themeColor == nil && page.backgroundColor == nil)
                let events = EventReader(page.events)
                let theme = BDKColor(hex: "#336699")
                let background = BDKColor(red: 1, green: 1, blue: 1, alpha: 0.5)
                try runtime.stub.setColors(of: page, theme: theme, background: nil)
                #expect(page.themeColor == theme && page.backgroundColor == nil)
                #expect(page.themeColor?.hex == "#336699ff")
                try runtime.stub.setColors(of: page, theme: nil, background: background)
                #expect(page.themeColor == nil)
                #expect(page.backgroundColor?.hex == "#ffffff80")
                let isColors: (BDKWebContents.Event) -> Bool = {
                    if case .colorsChanged = $0 { true } else { false }
                }
                #expect(
                    try await events.next(where: isColors)
                        == .colorsChanged(theme: theme, background: nil))
                let cleared = try await events.next(where: isColors)
                guard case .colorsChanged(nil, let reported?) = cleared else {
                    Issue.record("expected a cleared theme, got \(String(describing: cleared))")
                    return
                }
                #expect(reported.hex == "#ffffff80")
            }
        }

        @Test func aColorReadsAndWritesItsHex() {
            #expect(BDKColor(hex: "#336699")?.hex == "#336699ff")
            #expect(BDKColor(hex: "#33669980")?.alpha == Double(0x80) / 255)
            #expect(BDKColor(hex: "336699") == nil && BDKColor(hex: "#3366") == nil)
            #expect(BDKColor(hex: "#zz6699") == nil)
        }

        @Test func theHoveredLinkComesAndGoes() async throws {
            try await withProfile { runtime, profile in
                let page = try profile.webContents.create()
                let events = EventReader(page.events)
                try runtime.stub.hoverLink(page2, on: page)
                try runtime.stub.hoverLink(nil, on: page)
                #expect(await events.next() == .hoveredLinkChanged(page2))
                #expect(await events.next() == .hoveredLinkChanged(nil))
            }
        }

        @Test func theFaviconIsThePagesUntilTheNextDocument() async throws {
            try await withProfile { runtime, profile in
                let page = try profile.webContents.create()
                try await page.navigate(to: page1)
                let events = EventReader(page.events)
                try runtime.stub.setFavicon(icon, png: png, on: page)
                #expect(await events.next() == .faviconChanged(icon))
                let favicon = try #require(page.favicon)
                #expect(favicon.url == icon && favicon.data == png)
                #expect(favicon.image != nil)
                try await page.navigate(to: page2)
                _ = try await events.next { $0 == .faviconChanged(nil) }
                #expect(page.favicon == nil)
            }
        }

        @Test func favoritesGetTheStoredIconWithNoPage() async throws {
            try await withProfile { runtime, profile in
                #expect(try await profile.favicons.get(for: page1, size: 32) == nil)
                let page = try profile.webContents.create()
                try await page.navigate(to: page1)
                try runtime.stub.setFavicon(icon, png: png, on: page)
                try await page.close()
                let stored = try #require(try await profile.favicons.get(for: page1, size: 32))
                #expect(stored.url == icon && stored.data == png)
                #expect(try await profile.favicons.get(for: page2) == nil)
            }
        }

        @Test func theCertificateIsTheCommittedDocuments() async throws {
            try await withProfile { runtime, profile in
                let page = try profile.webContents.create()
                #expect(page.certificate == nil && !page.hasCertificateException)
                let certificate = BDKWebContents.Certificate(
                    id: "AB12", subject: "example.com", issuer: "Example CA",
                    validFrom: Date(timeIntervalSince1970: 1_700_000_000),
                    validUntil: Date(timeIntervalSince1970: 1_800_000_000), serialNumber: "01",
                    dnsNames: ["example.com"])
                try runtime.stub.scriptCertificate(certificate, for: page1)
                try await page.navigate(to: page1)
                #expect(page.certificate == certificate)
                try await page.navigate(to: page2)
                #expect(page.certificate == nil)
                try runtime.stub.allowCertificateError(on: page)
                #expect(page.hasCertificateException)
            }
        }
    }
}
