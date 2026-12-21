import Foundation
import ImageIO

// Compare exported, display-referred frames. This is a difference test, not a perceptual score.
private func luma(_ mode: Mode, _ frame: Int) throws -> [Int16] {
    let path = root.appendingPathComponent(mode.rawValue).appendingPathComponent(String(format: "%03d.png", frame))
    guard let src = CGImageSourceCreateWithURL(path as CFURL, nil),
          let image = CGImageSourceCreateImageAtIndex(src, 0, nil),
          image.width == 1920, image.height == 1080 else { throw Failure("Missing frame \(frame)") }
    var bytes = [UInt8](repeating: 0, count: 1920*1080*4)
    try bytes.withUnsafeMutableBytes { raw in
        guard let ctx = CGContext(data: raw.baseAddress, width: 1920, height: 1080, bitsPerComponent: 8,
                                  bytesPerRow: 1920*4, space: CGColorSpace(name: CGColorSpace.sRGB)!,
                                  bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue) else { throw Failure("Color decode") }
        ctx.draw(image, in: CGRect(x: 0, y: 0, width: 1920, height: 1080))
    }
    return stride(from: 0, to: bytes.count, by: 4).map { i in
        let sum = 54*Int(bytes[i]) + 183*Int(bytes[i+1]) + 19*Int(bytes[i+2])
        return Int16(sum >> 8)
    }
}

private struct Mean {
    var total = 0, n = 0
    mutating func add(_ x: Int16) { total += Int(abs(x)); n += 1 }
    var value: Double { Double(total)/Double(n) }
}

func compare(_ modes: [Mode]) throws {
    for mode in modes {
        var still = Mean(), edges = Mean(), delta = Mean(), orbit = Mean()
        var prior = [Int16](repeating: 0, count: 1920*1080)
        for frame in [15] + Array(48...59) {
            try autoreleasepool {
                let reference = try luma(.native,frame), scaled = try luma(mode,frame)
                for i in 1920..<reference.count {
                    let diff = scaled[i]-reference[i]
                    let edge = abs(reference[i]-reference[i-1]) > 24 || abs(reference[i]-reference[i-1920]) > 24
                    if frame == 15 {
                        if edge { still.add(diff) }
                        continue
                    }
                    orbit.add(diff)
                    if edge { edges.add(diff) }
                    if frame > 48 { delta.add(diff-prior[i]) }
                    prior[i] = diff
                }
            }
        }
        print(mode.rawValue, String(format: "luma MAE still edges %.2f, orbit %.2f, orbit edges %.2f, frame delta %.2f",
                                    still.value, orbit.value, edges.value, delta.value))
    }
}
