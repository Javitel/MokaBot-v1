import SwiftUI
import UIKit

/// The web pages' colours (data/style.css): dark like the MokaBot's screen,
/// light when the phone is in light mode.
enum Moka {
    static let bg = adaptive(dark: 0x121010, light: 0xF5F1EC)
    static let surface = adaptive(dark: 0x1C1916, light: 0xFFFFFF)
    static let surface2 = adaptive(dark: 0x26221E, light: 0xF1EBE5)
    static let border = adaptive(dark: 0x36302A, light: 0xE3DAD1)
    static let text = adaptive(dark: 0xF2EDE8, light: 0x2A221D)
    static let muted = adaptive(dark: 0xA39A92, light: 0x776B62)
    static let accent = UIColor(rgb: 0xEB9039)
    static let onAccent = UIColor(rgb: 0x1A1410)

    private static func adaptive(dark: UInt32, light: UInt32) -> UIColor {
        UIColor { $0.userInterfaceStyle == .dark ? UIColor(rgb: dark) : UIColor(rgb: light) }
    }
}

extension UIColor {
    convenience init(rgb: UInt32) {
        self.init(red: CGFloat((rgb >> 16) & 0xFF) / 255, green: CGFloat((rgb >> 8) & 0xFF) / 255,
                  blue: CGFloat(rgb & 0xFF) / 255, alpha: 1)
    }
}

/// A card as on the pages (.card).
struct MokaCard<Content: View>: View {
    let title: String
    @ViewBuilder let content: Content

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            Text(title.uppercased())
                .font(.footnote.weight(.bold))
                .kerning(1)
                .foregroundColor(Color(Moka.muted))
            content
        }
        .padding(16)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(RoundedRectangle(cornerRadius: 14).fill(Color(Moka.surface)))
        .overlay(RoundedRectangle(cornerRadius: 14).stroke(Color(Moka.border), lineWidth: 1))
    }
}

/// Main action: filled with the accent colour.
struct MokaPrimaryButtonStyle: ButtonStyle {
    @Environment(\.isEnabled) private var isEnabled

    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.body.weight(.bold))
            .foregroundColor(Color(Moka.onAccent))
            .frame(maxWidth: .infinity, minHeight: 50)
            .background(RoundedRectangle(cornerRadius: 12).fill(Color(Moka.accent)))
            .opacity(isEnabled ? (configuration.isPressed ? 0.8 : 1) : 0.45)
    }
}
