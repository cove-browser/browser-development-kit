import Foundation

/// An sRGB color a page declares or paints, such as `page.themeColor`; each component is 0 to 1.
public struct BDKColor: Sendable, Hashable {
    public var red: Double
    public var green: Double
    public var blue: Double
    public var alpha: Double

    public init(red: Double, green: Double, blue: Double, alpha: Double = 1) {
        self.red = red
        self.green = green
        self.blue = blue
        self.alpha = alpha
    }

    /// The color of `0xAARRGGBB`, as the C ABI has it; nil for 0, which is none.
    init?(argb: UInt32) {
        guard argb != 0 else { return nil }
        func component(_ shift: UInt32) -> Double { Double((argb >> shift) & 0xFF) / 255 }
        self.init(red: component(16), green: component(8), blue: component(0), alpha: component(24))
    }

    /// The color of `#rrggbb` or `#rrggbbaa`; nil for anything else.
    public init?(hex: String) {
        guard hex.first == "#", hex.count == 7 || hex.count == 9,
            hex.dropFirst().allSatisfy(\.isHexDigit),
            let value = UInt32(hex.dropFirst(), radix: 16)
        else { return nil }
        let rgba = hex.count == 7 ? value << 8 | 0xFF : value
        self.init(argb: rgba >> 8 | rgba << 24)
    }

    /// `#rrggbbaa`, in lower case.
    public var hex: String {
        func byte(_ component: Double) -> String {
            let value = Int((min(max(component, 0), 1) * 255).rounded())
            return String(value, radix: 16).leftPadded(to: 2)
        }
        return "#" + byte(red) + byte(green) + byte(blue) + byte(alpha)
    }
}

extension String {
    fileprivate func leftPadded(to width: Int) -> String {
        String(repeating: "0", count: max(0, width - count)) + self
    }
}
