import CBDK
import Foundation

extension BDKWebContents {
    /// What an address field may show now (`State.displayURL`), or the last value read once the
    /// page is gone.
    public var displayURL: URL? { current.displayURL }
    public var isFullscreen: Bool { current.isFullscreen }
    public var isInPictureInPicture: Bool { current.isInPictureInPicture }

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
