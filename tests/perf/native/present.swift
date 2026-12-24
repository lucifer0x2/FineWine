// Does it cost anything to ask for the drawable before the frame's work goes to the GPU? DXMT does that: one command buffer
// for the frame, nextDrawable() while it is encoded, then the commit. The other way commits the scene first and presents with
// a second buffer. Frames come from one thread, are encoded on another, and at most three are on their way, as in DXMT.
//
// Opens a small window on the second display, or on the only one with --main. It never takes the keyboard.
// swiftc -O present.swift -o present && ./present
import AppKit
import Metal
import QuartzCore

let device = MTLCreateSystemDefaultDevice()!, queue = device.makeCommandQueue()!
let width = 1512, height = 949
let library = try! device.makeLibrary(source: """
    #include <metal_stdlib>
    using namespace metal;
    vertex float4 corners(uint i [[vertex_id]]) { return float4(float2((i << 1) & 2, i & 2)*2 - 1, 0, 1); }
    fragment float4 work(float4 p [[position]], constant uint &steps [[buffer(0)]]) {
      float a = p.x*.001, b = p.y*.001;
      for (uint i = 0; i < steps; ++i) { float t = fract(a*b + a + .37); b = fract(b*1.31 + t); a = t; }
      return float4(a, b, .5, 1); }
    fragment float4 copy(float4 p [[position]], texture2d<float, access::read> image [[texture(0)]]) { return image.read(uint2(p.xy)); }
    """, options: nil)

func pipeline(_ name: String) -> MTLRenderPipelineState {
    let it = MTLRenderPipelineDescriptor()
    it.vertexFunction = library.makeFunction(name: "corners")
    it.fragmentFunction = library.makeFunction(name: name)
    it.colorAttachments[0].pixelFormat = .bgra8Unorm
    return try! device.makeRenderPipelineState(descriptor: it)
}
let work = pipeline("work"), copy = pipeline("copy")
let scene: MTLTexture = {
    let it = MTLTextureDescriptor.texture2DDescriptor(pixelFormat: .bgra8Unorm, width: width, height: height, mipmapped: false)
    it.usage = [.renderTarget, .shaderRead]
    it.storageMode = .private
    return device.makeTexture(descriptor: it)!
}()

func draw(_ buffer: MTLCommandBuffer, _ state: MTLRenderPipelineState, to target: MTLTexture, from image: MTLTexture? = nil, steps: UInt32 = 0) {
    let pass = MTLRenderPassDescriptor()
    pass.colorAttachments[0].texture = target
    pass.colorAttachments[0].loadAction = .dontCare
    pass.colorAttachments[0].storeAction = .store
    let encoder = buffer.makeRenderCommandEncoder(descriptor: pass)!
    var steps = steps
    encoder.setRenderPipelineState(state)
    encoder.setFragmentTexture(image, index: 0)
    encoder.setFragmentBytes(&steps, length: 4, index: 0)
    encoder.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)
    encoder.endEncoding()
}

let app = NSApplication.shared
app.setActivationPolicy(.accessory)
let screens = NSScreen.screens
guard let screen = CommandLine.arguments.contains("--main") ? screens.first : screens.dropFirst().first else {
    print("No second display. Use --main for the only one.")
    exit(2)
}
let panel = NSPanel(contentRect: NSRect(x: screen.frame.minX + 40, y: screen.frame.minY + 60, width: 252, height: 158),
                    styleMask: [.borderless, .nonactivatingPanel], backing: .buffered, defer: false)
let layer = CAMetalLayer()
layer.device = device
layer.pixelFormat = .bgra8Unorm
layer.framebufferOnly = false
layer.displaySyncEnabled = false
layer.drawableSize = CGSize(width: width, height: height)
let view = NSView()
view.wantsLayer = true
view.layer = layer
panel.contentView = view
panel.level = .floating
panel.orderFrontRegardless()

func now() -> Double { CACurrentMediaTime() }
func part(_ values: [Double], _ share: Double) -> Double {
    let sorted = values.sorted()
    return sorted.isEmpty ? -1 : sorted[min(sorted.count - 1, Int(Double(sorted.count)*share))]
}

func trial(_ name: String, steps: UInt32, split: Bool, rate: Double) {
    let seconds = 3.0, lock = NSLock(), flight = DispatchSemaphore(value: 3), done = DispatchGroup()
    let encoding = DispatchQueue(label: "encode", qos: .userInteractive)
    var ends: [Double] = [], delays: [Double] = [], waits: [Double] = []
    let begin = now()
    var next = begin
    while now() - begin < seconds {
        flight.wait()
        if rate > 0 {
            next = max(next + 1/rate, now() - 1/rate)
            while now() < next - 0.0003 { usleep(100) }
            while now() < next {}
        }
        let made = now()
        done.enter()
        encoding.async { autoreleasepool {
            let first = queue.makeCommandBuffer()!
            draw(first, work, to: scene, steps: steps)
            if split { first.commit() }
            let asked = now(), drawable = layer.nextDrawable()!, waited = now() - asked
            let last = split ? queue.makeCommandBuffer()! : first
            draw(last, copy, to: drawable.texture, from: scene)
            last.present(drawable)
            last.addCompletedHandler { buffer in
                if made > begin + 1 {
                    lock.withLock { ends.append(buffer.gpuEndTime); delays.append((buffer.gpuEndTime - made)*1000); waits.append(waited*1000) }
                }
                flight.signal()
                done.leave()
            }
            last.commit()
        } }
    }
    done.wait()
    let sorted = ends.sorted(), gaps = zip(sorted.dropFirst(), sorted).map { ($0 - $1)*1000 }
    print(name.padding(toLength: 34, withPad: " ", startingAt: 0), String(format: "%6.1f fps, start to picture ready %5.1f median %5.1f p99, between frames %5.1f p99, wait for the drawable %5.2f median %5.2f p99",
        Double(gaps.count)*1000/gaps.reduce(0, +), part(delays, 0.5), part(delays, 0.99), part(gaps, 0.99), part(waits, 0.5), part(waits, 0.99)))
}

DispatchQueue.global(qos: .userInteractive).async {
    func time(_ steps: UInt32) -> Double {
        let buffers = (0..<24).map { _ in let it = queue.makeCommandBuffer()!; draw(it, work, to: scene, steps: steps); it.commit(); return it }
        buffers[23].waitUntilCompleted()
        return (buffers[23].gpuEndTime - buffers[7].gpuEndTime)*1000/16
    }
    _ = time(200)
    let step = (time(400) - time(100))/300
    print("\(device.name), \(screen.localizedName), \(screen.maximumFramesPerSecond) Hz")
    for (label, rate) in [("120 a second", 120.0), ("no limit", 0)] {
        for ms in [4.0, 7.0] {
            for split in [false, true, true, false] {
                trial("\(label), GPU \(Int(ms)) ms, \(split ? "split" : "as DXMT")", steps: UInt32(ms/step), split: split, rate: rate)
            }
        }
    }
    exit(0)
}
app.run()
