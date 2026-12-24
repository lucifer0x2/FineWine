import Metal

let width = 1512, height = 949 // back buffer
let device = MTLCreateSystemDefaultDevice()!, queue = device.makeCommandQueue()!

func texture(_ format: MTLPixelFormat, _ w: Int = width, _ h: Int = height, shared: Bool = false) -> MTLTexture {
    let d = MTLTextureDescriptor.texture2DDescriptor(pixelFormat: format, width: w, height: h, mipmapped: false)
    d.usage = [.shaderRead, .renderTarget]
    d.storageMode = shared ? .shared : .private
    return device.makeTexture(descriptor: d)!
}

// One fullscreen draw, with nothing DXMT's Metal wrapper lacks.
struct Pass {
    let state: MTLRenderPipelineState, target: MTLTexture, sources: [MTLTexture]
    var load = false
}

struct Shaders {
    let library: MTLLibrary
    // `multiply` blends into the color the way the effect does in the game.
    func state(_ fragment: String, _ format: MTLPixelFormat, multiply: Bool = false) -> MTLRenderPipelineState {
        let d = MTLRenderPipelineDescriptor(), color = d.colorAttachments[0]!
        d.vertexFunction = library.makeFunction(name: "vs_present_quad")!
        d.fragmentFunction = library.makeFunction(name: fragment)!
        color.pixelFormat = format
        if multiply {
            color.isBlendingEnabled = true
            color.sourceRGBBlendFactor = .zero; color.destinationRGBBlendFactor = .sourceColor
            color.sourceAlphaBlendFactor = .zero; color.destinationAlphaBlendFactor = .one
        }
        return try! device.makeRenderPipelineState(descriptor: d)
    }
}

// Runs the passes in one command buffer and returns the GPU time in milliseconds.
@discardableResult func run(_ passes: [Pass]) -> Double {
    let buffer = queue.makeCommandBuffer()!
    for pass in passes {
        let d = MTLRenderPassDescriptor()
        d.colorAttachments[0].texture = pass.target
        d.colorAttachments[0].loadAction = pass.load ? .load : .dontCare
        d.colorAttachments[0].storeAction = .store
        let e = buffer.makeRenderCommandEncoder(descriptor: d)!
        e.setRenderPipelineState(pass.state)
        for (i, source) in pass.sources.enumerated() { e.setFragmentTexture(source, index: i) }
        var settings: [UInt32] = [100, 0, UInt32(width), UInt32(height)] // strength, split, size
        e.setFragmentBytes(&settings, length: 16, index: 0)
        e.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)
        e.endEncoding()
    }
    buffer.commit()
    buffer.waitUntilCompleted()
    precondition(buffer.status == .completed, "\(String(describing: buffer.error))")
    return (buffer.gpuEndTime-buffer.gpuStartTime)*1000
}

func floats(_ t: MTLTexture) -> [Float] {
    var out = [Float](repeating: 0, count: t.width*t.height)
    t.getBytes(&out, bytesPerRow: t.width*4, from: MTLRegionMake2D(0, 0, t.width, t.height), mipmapLevel: 0)
    return out
}
