// Renders DejaVu Sans Mono into the terminal's bitmap fonts: 4-bit coverage, two pixels a byte,
// for code points 32-126 and 160-255, at each cell size given. Usage: mkfont FONT.ttf OUT W H [W H ...]
import Foundation
import CoreGraphics
import CoreText

let a = CommandLine.arguments
let url = URL(fileURLWithPath: a[1]) as CFURL
guard let descs = CTFontManagerCreateFontDescriptorsFromURL(url) as? [CTFontDescriptor], let d = descs.first else { exit(1) }
var out = Data()
var i = 3
while i + 1 < a.count {
    let w = Int(a[i])!, h = Int(a[i + 1])!; i += 2
    let size = CGFloat(w) / 0.6021                        // DejaVu Sans Mono advances 0.602 em
    let font = CTFontCreateWithFontDescriptor(d, size, nil)
    let asc = CTFontGetAscent(font), desc = CTFontGetDescent(font)
    let base = (CGFloat(h) - (asc + desc)) / 2 + desc       // centre the line in the cell
    for cp in Array(32...126) + Array(160...255) {
        let ctx = CGContext(data: nil, width: w, height: h, bitsPerComponent: 8, bytesPerRow: w, space: CGColorSpaceCreateDeviceGray(), bitmapInfo: CGImageAlphaInfo.none.rawValue)!
        ctx.setFillColor(gray: 0, alpha: 1); ctx.fill(CGRect(x: 0, y: 0, width: w, height: h))
        ctx.setShouldAntialias(true); ctx.setAllowsFontSmoothing(false)
        var ch = UniChar(cp); var g = CGGlyph(0)
        CTFontGetGlyphsForCharacters(font, &ch, &g, 1)
        ctx.setFillColor(gray: 1, alpha: 1)
        var pos = CGPoint(x: 0, y: base.rounded())
        CTFontDrawGlyphs(font, &g, &pos, 1, ctx)
        let p = ctx.data!.bindMemory(to: UInt8.self, capacity: w * h)
        for y in 0..<h {                                     // top row first
            var x = 0
            while x < w {
                let v0 = Int(p[y * w + x]) * 15 / 255, v1 = x + 1 < w ? Int(p[y * w + x + 1]) * 15 / 255 : 0
                out.append(UInt8(v0 | v1 << 4)); x += 2
            }
        }
    }
}
try! out.write(to: URL(fileURLWithPath: a[2]))
