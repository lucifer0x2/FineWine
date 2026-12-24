import AVFoundation
import Metal

// A stationary camera isolates the grass motion. Write two full periods without
// repeating a boundary frame or including the window chrome.
func writeBreeze(_ renderer: Renderer) throws {
    let url = root.appendingPathComponent("breeze-\(UUID().uuidString).mp4")
    let writer = try AVAssetWriter(outputURL: url, fileType: .mp4)
    let input = AVAssetWriterInput(mediaType: .video, outputSettings: [
        AVVideoCodecKey: AVVideoCodecType.h264, AVVideoWidthKey: 1920, AVVideoHeightKey: 1080,
        AVVideoCompressionPropertiesKey: [AVVideoAverageBitRateKey: 18_000_000]
    ])
    let adaptor = AVAssetWriterInputPixelBufferAdaptor(assetWriterInput: input,
        sourcePixelBufferAttributes: [kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA,
                                      kCVPixelBufferWidthKey as String: 1920, kCVPixelBufferHeightKey as String: 1080])
    writer.add(input)
    try check(writer.startWriting(), "H.264 writer unavailable")
    writer.startSession(atSourceTime: .zero)
    guard let pool = adaptor.pixelBufferPool else { throw Failure("Missing pixel buffer pool") }
    for i in 0..<2*Scene.breezePeriod {
        try autoreleasepool {
            let deadline = Date().addingTimeInterval(10)
            while !input.isReadyForMoreMediaData {
                try check(writer.status == .writing && Date() < deadline, "Encoder stalled")
                Thread.sleep(forTimeInterval: 0.002)
            }
            let sample = try renderer.render(i, breeze: true)
            if i == 30 { try renderer.verifyPixels(sample, moving: true) }
            let data = try renderer.read(renderer.output)
            var storage: CVPixelBuffer?
            CVPixelBufferPoolCreatePixelBuffer(nil, pool, &storage)
            guard let buffer = storage else { throw Failure("Missing pixel buffer") }
            CVPixelBufferLockBaseAddress(buffer, [])
            let dst = CVPixelBufferGetBaseAddress(buffer)!
            let row = CVPixelBufferGetBytesPerRow(buffer)
            data.withUnsafeBytes { src in
                for y in 0..<1080 { memcpy(dst+y*row, src.baseAddress!+y*7680, 7680) }
            }
            CVPixelBufferUnlockBaseAddress(buffer, [])
            try check(adaptor.append(buffer, withPresentationTime: CMTime(value: Int64(i), timescale: 60)),
                      "Could not encode frame \(i)")
        }
    }
    input.markAsFinished()
    let done = DispatchSemaphore(value: 0)
    writer.finishWriting { done.signal() }
    try check(done.wait(timeout: .now()+30) == .success && writer.status == .completed, "Movie export failed")
    print(url.lastPathComponent)
}
