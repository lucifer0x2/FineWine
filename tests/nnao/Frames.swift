import Foundation
import Metal

// Depth of four benchmark frames as the game would store it, 24-bit. See frames.py for the format.
let sceneWidth = 1663, sceneHeight = 1043

func depthTexture(_ path: String) -> MTLTexture {
    let packed = try! Data(contentsOf: URL(fileURLWithPath: path)) as NSData
    let bytes = try! packed.decompressed(using: .zlib) as Data, n = sceneWidth*sceneHeight
    precondition(bytes.count == 3*n, "bad frame \(path)")
    var d = [Int32](repeating: 0, count: n)
    bytes.withUnsafeBytes { b in
        for y in 0..<sceneHeight { for x in 0..<sceneWidth {
            let i = y*sceneWidth+x
            let e = Int32(b[i]) | Int32(b[n+i]) << 8 | Int32(b[2*n+i]) << 16
            let left = x > 0 ? d[i-1] : 0, up = y > 0 ? d[i-sceneWidth] : 0
            let guess = x > 0 && y > 0 ? left+up-d[i-sceneWidth-1] : x > 0 ? left : up
            d[i] = (guess + (e >> 1 ^ -(e & 1))) & 0xffffff
        } }
    }
    // Copied through a draw: the shaders want a real depth texture.
    let source = texture(.r32Float, sceneWidth, sceneHeight, shared: true)
    source.replace(region: MTLRegionMake2D(0, 0, sceneWidth, sceneHeight), mipmapLevel: 0,
                   withBytes: d.map { Float($0)/16777215 }, bytesPerRow: sceneWidth*4)
    let library = try! device.makeLibrary(source: """
    #include <metal_stdlib>
    using namespace metal;
    struct Out { float depth [[depth(any)]]; };
    vertex float4 v(uint i [[vertex_id]]) { float2 u((i<<1)&2, i&2); return float4(u*float2(2,-2)+float2(-1,1), 0, 1); }
    fragment Out f(float4 p [[position]], texture2d<float, access::read> t [[texture(0)]]) { return {t.read(uint2(p.xy)).x}; }
    """, options: nil)
    let p = MTLRenderPipelineDescriptor(), s = MTLDepthStencilDescriptor(), r = MTLRenderPassDescriptor()
    p.vertexFunction = library.makeFunction(name: "v"); p.fragmentFunction = library.makeFunction(name: "f")
    p.depthAttachmentPixelFormat = .depth32Float
    s.depthCompareFunction = .always; s.isDepthWriteEnabled = true
    let out = texture(.depth32Float, sceneWidth, sceneHeight)
    r.depthAttachment.texture = out; r.depthAttachment.loadAction = .dontCare; r.depthAttachment.storeAction = .store
    let buffer = queue.makeCommandBuffer()!, e = buffer.makeRenderCommandEncoder(descriptor: r)!
    e.setRenderPipelineState(try! device.makeRenderPipelineState(descriptor: p))
    e.setDepthStencilState(device.makeDepthStencilState(descriptor: s)!)
    e.setFragmentTexture(source, index: 0)
    e.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)
    e.endEncoding(); buffer.commit(); buffer.waitUntilCompleted()
    return out
}
