import MetalKit
import MetalFX

enum Graphics: Int, CaseIterable {
    case off, on, `super`
    var label: String { String(describing: self).uppercased() }
}

enum Mode: String, CaseIterable {
    case native, bilinear, spatial, temporal, cinematic
    var fullSize: Bool { self == .native || self == .cinematic }
    var samples: [V2] {
        if self == .cinematic {
            return [V2(-0.125,-0.375), V2(0.375,-0.125), V2(-0.375,0.125), V2(0.125,0.375)]
        }
        return [.zero]
    }
    var width: Int { fullSize ? 1920 : 1280 }
    var height: Int { fullSize ? 1080 : 720 }
    var label: String {
        let name = self == .spatial || self == .temporal ? "MetalFX" : "Metal"
        return "\(name) \(rawValue)  \(width)×\(height) → 1920×1080"
    }
}

struct Unavailable: Error {
    let mode: Mode
}

struct Sample {
    let wall, gpu: Double
    let reset: Bool
    let scene: Scene
}

final class Renderer {
    let device: MTLDevice
    let queue: MTLCommandQueue
    let mode: Mode
    let vertices, indices: MTLBuffer
    let terrain, shadows, lens, superTerrain, superLens, display: MTLRenderPipelineState
    let depthState: MTLDepthStencilState
    let radiance, color, motion, depth, shadowMap, scaled, output: MTLTexture
    let spatial: MTLFXSpatialScaler?
    let temporal: MTLFXTemporalScaler?
    private var last: Int?
    private var priorView: Matrix?
    private var priorLighting = Graphics.on
    private var priorBreeze = false
    private var lastShadow: (transform: Matrix, wind: V4)?

    init(_ device: MTLDevice, _ mesh: Mesh, _ mode: Mode) throws {
        self.device = device
        self.mode = mode
        queue = device.makeCommandQueue()!
        vertices = device.makeBuffer(bytes: mesh.vertices, length: mesh.vertices.count * MemoryLayout<Vertex>.stride)!
        indices = device.makeBuffer(bytes: mesh.indices, length: mesh.indices.count * 4)!
        let src = try String(contentsOfFile: "tests/terrain/Terrain.metal", encoding: .utf8)
        let library = try device.makeLibrary(source: src, options: nil)
        // Compile both variants up front. OFF and ON use the original shader path.
        let options = MTLCompileOptions()
        options.preprocessorMacros = ["GRAPHICS_SUPER": NSNumber(value: 1)]
        let high = try device.makeLibrary(source: src, options: options)
        func pipeline(_ vs: String, _ fs: String?, _ formats: [MTLPixelFormat],
                      depth: Bool, fragments: MTLLibrary? = nil) throws -> MTLRenderPipelineState {
            let p = MTLRenderPipelineDescriptor()
            p.vertexFunction = library.makeFunction(name: vs)
            if let fs { p.fragmentFunction = (fragments ?? library).makeFunction(name: fs) }
            for (i, fmt) in formats.enumerated() { p.colorAttachments[i].pixelFormat = fmt }
            if fs == "lens" && mode == .cinematic {
                let target = p.colorAttachments[0]!
                target.isBlendingEnabled = true
                target.sourceRGBBlendFactor = .one
                target.destinationRGBBlendFactor = .one
                target.sourceAlphaBlendFactor = .one
                target.destinationAlphaBlendFactor = .one
            }
            if depth { p.depthAttachmentPixelFormat = .depth32Float }
            return try device.makeRenderPipelineState(descriptor: p)
        }
        terrain = try pipeline("terrainVertex", "material", [.rgba16Float, .rg16Float], depth: true)
        shadows = try pipeline("shadowVertex", nil, [], depth: true)
        lens = try pipeline("screen", "lens", [.rgba16Float], depth: false)
        superTerrain = try pipeline("terrainVertex", "material", [.rgba16Float, .rg16Float], depth: true, fragments: high)
        superLens = try pipeline("screen", "lens", [.rgba16Float], depth: false, fragments: high)
        display = try pipeline("screen", "display", [.bgra8Unorm_srgb], depth: false)
        let state = MTLDepthStencilDescriptor()
        state.isDepthWriteEnabled = true
        state.depthCompareFunction = .less
        depthState = device.makeDepthStencilState(descriptor: state)!

        let w = mode.width, h = mode.height
        if mode == .spatial {
            guard MTLFXSpatialScalerDescriptor.supportsDevice(device) else { throw Unavailable(mode: mode) }
            let d = MTLFXSpatialScalerDescriptor()
            d.inputWidth = w
            d.inputHeight = h
            d.outputWidth = 1920
            d.outputHeight = 1080
            d.colorTextureFormat = .rgba16Float
            d.outputTextureFormat = .rgba16Float
            d.colorProcessingMode = .linear
            spatial = d.makeSpatialScaler(device: device)
            guard spatial != nil else { throw Unavailable(mode: mode) }
        } else { spatial = nil }
        if mode == .temporal {
            guard MTLFXTemporalScalerDescriptor.supportsDevice(device) else { throw Unavailable(mode: mode) }
            let d = MTLFXTemporalScalerDescriptor()
            d.inputWidth = w
            d.inputHeight = h
            d.outputWidth = 1920
            d.outputHeight = 1080
            d.colorTextureFormat = .rgba16Float
            d.outputTextureFormat = .rgba16Float
            d.motionTextureFormat = .rg16Float
            d.depthTextureFormat = .depth32Float
            d.isAutoExposureEnabled = false
            temporal = d.makeTemporalScaler(device: device)
            guard temporal != nil else { throw Unavailable(mode: mode) }
        } else { temporal = nil }

        func texture(_ format: MTLPixelFormat, _ width: Int, _ height: Int,
                     _ extra: MTLTextureUsage = []) throws -> MTLTexture {
            let d = MTLTextureDescriptor.texture2DDescriptor(pixelFormat: format, width: width,
                                                             height: height, mipmapped: false)
            d.storageMode = .private
            d.usage = [.renderTarget, .shaderRead, extra]
            guard let t = device.makeTexture(descriptor: d) else { throw Failure("Texture allocation failed") }
            return t
        }
        shadowMap = try texture(.depth32Float, 4096, 4096)
        radiance = try texture(.rgba16Float, w, h)
        color = try texture(.rgba16Float, w, h, spatial?.colorTextureUsage ?? temporal?.colorTextureUsage ?? [])
        motion = try texture(.rg16Float, w, h, temporal?.motionTextureUsage ?? [])
        depth = try texture(.depth32Float, w, h, temporal?.depthTextureUsage ?? [])
        if let usage = temporal?.outputTextureUsage ?? spatial?.outputTextureUsage {
            scaled = try texture(.rgba16Float, 1920, 1080, usage)
        } else { scaled = color }
        output = try texture(.bgra8Unorm_srgb, 1920, 1080)
        spatial?.colorTexture = color
        spatial?.outputTexture = scaled
        temporal?.colorTexture = color
        temporal?.depthTexture = depth
        temporal?.motionTexture = motion
        temporal?.outputTexture = scaled
        temporal?.isDepthReversed = false
        temporal?.motionVectorScaleX = 1
        temporal?.motionVectorScaleY = 1
        temporal?.preExposure = 1
    }

    func invalidate() {
        last = nil
        lastShadow = nil
    }

    private func finish(_ cb: MTLCommandBuffer) throws {
        cb.commit()
        cb.waitUntilCompleted()
        guard cb.status == .completed else { throw cb.error ?? Failure("GPU command failed") }
    }

    @discardableResult
    func render(_ frame: Int, breeze: Bool = false, orbit: Orbit? = nil, graphics: Graphics = .on) throws -> Sample {
        let start = CACurrentMediaTime()
        let (cb,scene,reset) = encode(frame,breeze,orbit,graphics,output)
        try finish(cb)
        return Sample(wall: (CACurrentMediaTime()-start)*1000, gpu: (cb.gpuEndTime-cb.gpuStartTime)*1000,
                      reset: reset, scene: scene)
    }

    // Keep AppKit free to receive new pointer positions while the GPU works.
    // Commands on the same queue use tracked textures and inline scene constants.
    func present(_ frame: Int, orbit: Orbit, graphics: Graphics, drawable: CAMetalDrawable,
                 slots: DispatchSemaphore) {
        let (cb,_,_) = encode(frame,true,orbit,graphics,drawable.texture)
        cb.addCompletedHandler { completed in
            slots.signal()
            if completed.status != .completed {
                let message = completed.error?.localizedDescription ?? "GPU command failed"
                DispatchQueue.main.async {
                    fputs("Display failed: \(message)\n",stderr)
                    exit(1)
                }
            }
        }
        cb.present(drawable)
        cb.commit()
    }

    private func encode(_ frame: Int, _ breeze: Bool, _ orbit: Orbit?, _ graphics: Graphics,
                        _ destination: MTLTexture) -> (MTLCommandBuffer, Scene, Bool) {
        let reset = last != frame-1 || (!breeze && frame == Scene.cut) || graphics != priorLighting ||
                    priorBreeze != breeze || (priorView == nil) != (orbit == nil)
        var scene = Scene(frame: frame, width: mode.width, height: mode.height, temporal: temporal != nil, breeze: breeze)
        if let orbit {
            (scene.eye,scene.current) = orbit.camera
            scene.previous = reset ? scene.current : priorView ?? scene.current
        }
        var opticsSettings = V2(graphics == .off ? 0 : 1, orbit.map { $0.distance - 0.08 } ?? 3.89)
        let cb = queue.makeCommandBuffer()!
        func drawMesh(shadow: Bool) {
            let pass = MTLRenderPassDescriptor()
            pass.depthAttachment.texture = shadow ? shadowMap : depth
            pass.depthAttachment.loadAction = .clear
            pass.depthAttachment.clearDepth = 1
            pass.depthAttachment.storeAction = .store
            if !shadow {
                for (i, t) in [radiance, motion].enumerated() {
                    pass.colorAttachments[i].texture = t
                    pass.colorAttachments[i].loadAction = .clear
                    pass.colorAttachments[i].storeAction = .store
                }
            }
            let e = cb.makeRenderCommandEncoder(descriptor: pass)!
            e.setRenderPipelineState(shadow ? shadows : (graphics == .super ? superTerrain : terrain))
            e.setDepthStencilState(depthState)
            e.setVertexBuffer(vertices, offset: 0, index: 0)
            e.setVertexBytes(&scene, length: MemoryLayout<Scene>.stride, index: 1)
            if !shadow {
                e.setFragmentBytes(&scene, length: MemoryLayout<Scene>.stride, index: 1)
                e.setFragmentBytes(&opticsSettings, length: MemoryLayout<V2>.stride, index: 2)
                e.setFragmentTexture(shadowMap, index: 0)
            }
            e.drawIndexedPrimitives(type: .triangle, indexCount: indices.length/4,
                                    indexType: .uint32, indexBuffer: indices, indexBufferOffset: 0)
            e.endEncoding()
        }
        // With a fixed mesh, shadowVertex only reads the light transform and
        // wind. Paused drags and preset comparisons can reuse the tracked map
        // on this queue even when camera history has to be reset.
        if lastShadow?.wind != scene.wind || lastShadow?.transform != scene.shadow {
            drawMesh(shadow: true)
            lastShadow = (scene.shadow, scene.wind)
        }
        let samples = mode.samples
        var gain = 1 / Float(samples.count)
        for (index, offset) in samples.enumerated() {
            if mode == .cinematic {
                scene.raster.z = offset.x
                scene.raster.w = offset.y
            }
            drawMesh(shadow: false)
            let optics = MTLRenderPassDescriptor()
            optics.colorAttachments[0].texture = color
            optics.colorAttachments[0].loadAction = index == 0 ? .clear : .load
            optics.colorAttachments[0].storeAction = .store
            let filter = cb.makeRenderCommandEncoder(descriptor: optics)!
            filter.setRenderPipelineState(graphics == .super ? superLens : lens)
            filter.setFragmentTexture(radiance, index: 0)
            filter.setFragmentTexture(depth, index: 1)
            filter.setFragmentBytes(&gain, length: 4, index: 0)
            filter.setFragmentBytes(&scene, length: MemoryLayout<Scene>.stride, index: 1)
            filter.setFragmentBytes(&opticsSettings, length: MemoryLayout<V2>.stride, index: 2)
            filter.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)
            filter.endEncoding()
        }
        spatial?.encode(commandBuffer: cb)
        if let temporal {
            // MetalFX takes the screen displacement of the projected geometry.
            temporal.jitterOffsetX = -scene.raster.z
            temporal.jitterOffsetY = -scene.raster.w
            temporal.reset = reset
            temporal.encode(commandBuffer: cb)
        }
        let pass = MTLRenderPassDescriptor()
        pass.colorAttachments[0].texture = destination
        pass.colorAttachments[0].loadAction = .dontCare
        pass.colorAttachments[0].storeAction = .store
        let e = cb.makeRenderCommandEncoder(descriptor: pass)!
        e.setRenderPipelineState(display)
        e.setFragmentTexture(scaled, index: 0)
        e.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)
        e.endEncoding()
        last = frame
        priorLighting = graphics
        priorBreeze = breeze
        priorView = orbit == nil ? nil : scene.current
        return (cb, scene, reset)
    }

    func read(_ texture: MTLTexture) throws -> Data {
        let row = texture.width * (texture.pixelFormat == .rgba16Float ? 8 : 4)
        let n = row * texture.height
        let buffer = device.makeBuffer(length: n, options: .storageModeShared)!
        let cb = queue.makeCommandBuffer()!
        let blit = cb.makeBlitCommandEncoder()!
        blit.copy(from: texture, sourceSlice: 0, sourceLevel: 0, sourceOrigin: .init(),
                  sourceSize: MTLSize(width: texture.width, height: texture.height, depth: 1),
                  to: buffer, destinationOffset: 0, destinationBytesPerRow: row, destinationBytesPerImage: n)
        blit.endEncoding()
        try finish(cb)
        return Data(bytes: buffer.contents(), count: n)
    }
}
