import MetalKit
import ImageIO

let root = URL(fileURLWithPath: "build/terrain", isDirectory: true)

func writeGuest(_ mesh: Mesh) throws {
    var data = [UInt32(mesh.vertices.count), UInt32(mesh.indices.count), UInt32(Scene.count)]
        .withUnsafeBytes { Data($0) }
    mesh.vertices.withUnsafeBytes { data.append(contentsOf: $0) }
    mesh.indices.withUnsafeBytes { data.append(contentsOf: $0) }
    for frame in 0..<Scene.count {
        var scene = Scene(frame: frame, width: 1920, height: 1080, temporal: false)
        withUnsafeBytes(of: &scene) { data.append(contentsOf: $0) }
    }
    try data.write(to: root.appendingPathComponent("scene.bin"))
}

func png(_ data: Data, _ url: URL, rgba: Bool = false) throws {
    try check(data.count == 1920*1080*4, "Unexpected frame size")
    let info = rgba ? CGImageAlphaInfo.noneSkipLast.rawValue :
        CGBitmapInfo.byteOrder32Little.rawValue | CGImageAlphaInfo.noneSkipFirst.rawValue
    guard let image = CGImage(width: 1920, height: 1080, bitsPerComponent: 8, bitsPerPixel: 32,
                              bytesPerRow: 1920*4, space: CGColorSpace(name: CGColorSpace.sRGB)!,
                              bitmapInfo: CGBitmapInfo(rawValue: info), provider: CGDataProvider(data: data as CFData)!,
                              decode: nil, shouldInterpolate: false, intent: .defaultIntent),
          let dest = CGImageDestinationCreateWithURL(url as CFURL, "public.png" as CFString, 1, nil)
    else { throw Failure("PNG creation failed") }
    CGImageDestinationAddImage(dest, image, nil)
    try check(CGImageDestinationFinalize(dest), "PNG export failed")
}

extension Renderer {
    // Independently reconstruct world positions from GPU depth and reproject into the previous view.
    @discardableResult
    func verifyPixels(_ sample: Sample, moving: Bool) throws -> Data {
        let s = sample.scene
        let pixels = try read(output), z = try read(depth), flow = try read(motion)
        let inv = s.current.inverse
        let size = V2(s.raster.x, s.raster.y), jitter = V2(s.raster.z, s.raster.w)
        var low: Float = 1, high: Float = 0, maxFlow: Float = 0, error: Float = 0
        var dark = 255, bright = 0, count = 0, bent = 0
        let axis = s.previous * V4(1,-0.13,0.35,0)
        for y in stride(from: 20, to: mode.height, by: 27) {
            for x in stride(from: 20, to: mode.width, by: 31) {
                let offset = 4*(y*mode.width+x)
                let d = z.withUnsafeBytes { $0.load(fromByteOffset: offset, as: Float.self) }
                let mv = flow.withUnsafeBytes { V2($0.load(fromByteOffset: offset, as: SIMD2<Float16>.self)) }
                try check(d >= 0 && d <= 1 && length(mv).isFinite, "Non-finite G-buffer")
                if d == 1 { continue }
                low = min(low,d)
                high = max(high,d)
                count += 1
                let uv = (V2(Float(x),Float(y))+0.5+jitter)/size
                let clip = V4(uv.x*2-1,1-uv.y*2,d,1)
                let world = inv * clip
                let prev = s.previous * world
                let expected = (V2(prev.x,prev.y)/prev.w - V2(clip.x,clip.y))*V2(0.5,-0.5)*size
                var residual = mv-expected
                // Above the ground, wind can add motion only along its projected 3D axis.
                if moving && world.y/world.w > 0.24 {
                    let line = (V2(axis.x,axis.y) - V2(prev.x,prev.y)*(axis.w/prev.w))*V2(size.x,-size.y)
                    let direction = normalize(line)
                    if length(residual) > 0.18 { bent += 1 }
                    residual -= direction * dot(direction,residual)
                }
                error = max(error, length(residual))
                maxFlow = max(maxFlow, length(mv))
            }
        }
        for i in stride(from: 2, to: pixels.count, by: 4*997) {
            dark = min(dark,Int(pixels[i]))
            bright = max(bright,Int(pixels[i]))
        }
        try check(count > 500 && high-low > 0.01 && bright-dark > 60, "Uniform depth or output")
        try check(moving ? maxFlow > 1 : maxFlow < 0.01, "Unexpected motion \(maxFlow)")
        if moving { try check(bent > 4, "No wind motion detected") }
        try check(error < 0.12, "Reprojection error \(error) px")
        print("GPU OK: depth \(low)...\(high), R \(dark)...\(bright), max flow \(maxFlow), wind samples \(bent), error \(error) px")
        return pixels
    }

    func save(_ frame: Int, _ sample: Sample, buffers: Bool) throws {
        let directory = root.appendingPathComponent(mode.rawValue)
        try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
        let file = directory.appendingPathComponent(String(format: "%03d", frame))
        try png(read(output), file.appendingPathExtension("png"))
        if buffers {
            try read(color).write(to: file.appendingPathExtension("rgba16f"))
            try read(depth).write(to: file.appendingPathExtension("depth32f"))
            try read(motion).write(to: file.appendingPathExtension("rg16f"))
        }
        let s = sample.scene
        func floats<T>(_ value: T) -> [Float] {
            withUnsafeBytes(of: value) { Array($0.bindMemory(to: Float.self)) }
        }
        let metadata: [String: Any] = [
            "frame": frame, "seconds": Double(frame)/60, "backend": mode.label,
            "input": [mode.width, mode.height], "output": [1920,1080],
            "wind": floats(s.wind), "previousWind": floats(s.previousWind),
            "near": Scene.near, "far": Scene.far, "eye": floats(s.eye), "light": floats(s.light),
            "currentVP": floats(s.current), "previousVP": floats(s.previous), "shadowVP": floats(s.shadow),
            "sampleOffsets": mode == .cinematic ? mode.samples.map { [$0.x,$0.y] } : [[s.raster.z,s.raster.w]],
            "jitter": mode == .temporal ? [-s.raster.z,-s.raster.w] : [Float(0),Float(0)],
            "reset": sample.reset, "exposure": 1,
            "graphicsEnhancement": true, "neuralRendering": false, "rawBuffers": buffers
        ]
        try JSONSerialization.data(withJSONObject: metadata, options: [.prettyPrinted,.sortedKeys])
            .write(to: file.appendingPathExtension("json"))
    }

    // Scene derives the previous camera and wind from the index. Stateless
    // modes need just one predecessor to reproduce the exported reset flag.
    // Temporal only needs the history since the last camera cut.
    func seek(_ frame: Int) throws -> Sample {
        invalidate()
        let historyStart = frame >= Scene.cut ? Scene.cut : 0
        let first = temporal == nil ? max(0, frame-1) : historyStart
        for i in first..<frame {
            try autoreleasepool {
                let sample = try render(i)
                try check(sample.reset == (i == first), "Unexpected reset during seek at \(i)")
            }
        }
        let sample = try render(frame)
        try check(sample.reset == (frame == 0 || frame == Scene.cut), "History reset at \(frame)")
        return sample
    }

    func test(export: Bool) throws {
        invalidate()
        var cutPixels: Data?
        var references = [(Int, Data)]()
        for i in 0...(Scene.cut+1) {
            try autoreleasepool {
                let sample = try render(i)
                try check(sample.reset == (i == 0 || i == Scene.cut), "History reset at \(i)")
                if [15,55,Scene.cut,Scene.cut+1].contains(i) {
                    let moving = i == 55 || i == Scene.cut+1
                    let pixels = try verifyPixels(sample, moving: moving)
                    if moving { references.append((i,pixels)) }
                    if i == Scene.cut && temporal != nil { cutPixels = pixels }
                }
                let capture = i == 15 || (48...59).contains(i) || i >= Scene.cut-1
                if export && capture { try save(i, sample, buffers: mode == .native) }
            }
        }
        invalidate()
        let next = try render(70)
        try check(next.reset, "Missing invalidation")
        if let cutPixels {
            try render(Scene.cut)
            let replay = try read(output)
            let mean = zip(cutPixels, replay).reduce(0) { $0 + abs(Int($1.0)-Int($1.1)) }
            let delta = Double(mean)/Double(replay.count)
            try check(delta < 0.1, "History leaked into cut: \(delta)")
            print("Cut replay mean byte difference \(delta)")
        }
        for (frame,pixels) in references {
            _ = try seek(frame)
            let replay = try read(output)
            try check(replay == pixels, "Frame \(frame) seek differed from sequential rendering")
        }
        print("Cut, invalidation and frame seek OK")
        try checkInteraction(save: false)
    }

    private func report(_ samples: [Sample], _ label: String, run: Int) {
        func stats(_ values: [Double]) -> String {
            let a = values.sorted()
            guard a.allSatisfy({ $0 > 0 }) else { return "n/a" }
            let mid = (a[(a.count-1)/2]+a[a.count/2])/2
            return String(format: "%.3f/%.3f", mid, a[Int(ceil(0.99*Double(a.count)))-1])
        }
        let wall = samples.map(\.wall)
        print("\(mode.rawValue) \(label) run \(run) n=\(wall.count) wall ms median/p99 \(stats(wall)) " +
              "GPU \(stats(samples.map(\.gpu))) stalls \(wall.filter { $0 > 33.3 }.count)")
    }

    func benchmark(graphics: Graphics = .on) throws {
        for run in 1...3 {
            invalidate()
            for i in 0..<24 { try autoreleasepool { _ = try render(i,graphics: graphics) } }
            var samples = [Sample]()
            for i in 24..<Scene.count {
                samples.append(try autoreleasepool { try render(i,graphics: graphics) })
            }
            report(samples, graphics.label, run: run)
        }
    }

    // Alternate the order within each pair to balance GPU load and clock changes.
    func benchmarkPaused() throws {
        for run in 1...3 {
            invalidate()
            var rebuilt = [Sample](), reused = [Sample]()
            for i in 0..<Scene.count {
                var camera = Orbit()
                camera.yaw += Float(i)*0.012
                for rebuild in i.isMultiple(of: 2) ? [true,false] : [false,true] {
                    if rebuild { invalidate() }
                    let sample = try autoreleasepool { try render(30, breeze: true, orbit: camera) }
                    if i < 24 { continue }
                    if rebuild { rebuilt.append(sample) } else { reused.append(sample) }
                }
            }
            report(rebuilt, "ON paused rebuild", run: run)
            report(reused, "ON paused reuse", run: run)
        }
    }
}

extension Renderer {
    func checkInteraction(save: Bool) throws {
        let camera = Orbit()
        var moved = camera
        moved.drag(V2(0.12,0.09),pan: false)
        moved.drag(V2(0.04,-0.035),pan: true)
        moved.zoom(0.44)
        let a = try render(28,breeze: true,orbit: camera)
        let b = try render(29,breeze: true,orbit: moved)
        try check(!b.reset && b.scene.previous == a.scene.current && b.scene.current != a.scene.current,
                  "Interactive reprojection history lost")
        let c = try render(30,breeze: true,orbit: moved,graphics: .off)
        try check(c.reset, "Lighting change retained history")
        let d = try render(31,breeze: true,orbit: moved,graphics: .super)
        let e = try render(32,breeze: true,orbit: moved,graphics: .super)
        let f = try render(33,breeze: true,orbit: moved,graphics: .on)
        try check(d.reset && !e.reset && f.reset, "Super history reset failed")
        // Drag at a fixed instant, then compare with a fresh shadow pass.
        try render(33,breeze: true,orbit: camera)
        let paused = try read(output)
        invalidate()
        try render(33,breeze: true,orbit: camera)
        let fresh = try read(output)
        try check(paused == fresh, "Paused camera drag changed shadow output")
        for (name,view) in [("view",camera),("detail",moved)] {
            let off = try render(30,breeze: true,orbit: view,graphics: .off)
            let baseline = try read(output), z = try read(depth)
            let on = try render(30,breeze: true,orbit: view)
            let enhanced = try read(output), newZ = try read(depth)
            try check(off.reset && on.reset && off.scene.current == on.scene.current &&
                      off.scene.wind == on.scene.wind && z == newZ, "A/B geometry mismatch")
            let high = try render(30,breeze: true,orbit: view,graphics: .super)
            let superPixels = try read(output), highZ = try read(depth)
            try check(high.reset && high.scene.current == on.scene.current &&
                      high.scene.wind == on.scene.wind && z == highZ, "Super geometry mismatch")
            try render(30,breeze: true,orbit: view)
            let restored = try read(output)
            try check(restored == enhanced, "Super leaked into ON")
            var difference = 0, extra = 0
            for i in stride(from: 0,to: baseline.count,by: 4) {
                extra += abs(Int(superPixels[i+1])-Int(enhanced[i+1]))
                difference += abs(Int(baseline[i+1])-Int(enhanced[i+1]))
            }
            let mean = Double(difference)/Double(baseline.count/4)
            let superMean = Double(extra)/Double(baseline.count/4)
            try check(superMean > 1, "Super did not change lighting")
            try check(mean > 1, "Enhancement did not change lighting")
            try render(30,breeze: true,orbit: view,graphics: .off)
            let replay = try read(output)
            try check(replay == baseline, "Lighting leaked into OFF")
            print("A/B \(name): identical depth, mean green delta \(mean), Super delta \(superMean), ON and OFF replay OK")
            if save {
                try png(baseline,root.appendingPathComponent("\(name)-off.png"))
                try png(superPixels,root.appendingPathComponent("\(name)-super.png"))
                try png(enhanced,root.appendingPathComponent("\(name)-on.png"))
            }
        }
    }
}
