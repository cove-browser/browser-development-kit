import AppKit

extension BDKFavicon {
    /// The icon decoded from its PNG bytes. Nil when they do not decode.
    public var image: NSImage? {
        NSImage(data: data)
    }
}
