// Does Metal build pipelines in parallel? Builds 24 new ones on 1 to 8 threads, ordinary ones and ones with object and mesh
// functions, which DXMT uses for tessellation and geometry shaders. No shader repeats, so no cache can answer.
//
// swiftc -O pipelines.swift -o pipelines && ./pipelines
import Foundation
import Metal

let device = MTLCreateSystemDefaultDevice()!
let count = 24, seed = Int.random(in: 1...1_000_000)

func source(_ number: Int) -> String {
    let lights = (0..<14).map { i in """
          { float3 l = normalize(q.light[\(i)].xyz + float3(\((i*7 + number) % 13), \(seed % 97), 3)), h = normalize(l + n.zxy);
            float d = saturate(dot(n, l));
            c += pow(saturate(dot(n, h)), \(i + 3 + number % 5).)*q.light[\(i)].w + d*d*c.zxy*.1 + sin(dot(l, h)*\(seed % 31 + i).);
            if (c.x > \(i + 2)) c *= q.light[\(i)].y; }
        """ }.joined(separator: "\n")
    return """
        #include <metal_stdlib>
        using namespace metal;
        struct V { float4 position [[position]]; float2 at; };
        struct Data { float4 light[16]; };
        struct Payload { float4 corner[4]; };
        vertex V vertices(uint i [[vertex_id]], constant Data &q [[buffer(0)]]) {
          V v; v.at = float2(i & 1, i >> 1)*\(number).5; v.position = q.light[i & 15]*float4(v.at, .5, 1) + \(seed)*.001; return v; }
        [[object, max_total_threadgroups_per_mesh_grid(4)]] void objects(object_data Payload &o [[payload]],
            mesh_grid_properties grid, constant Data &q [[buffer(0)]]) {
          for (int i = 0; i < 4; ++i) o.corner[i] = normalize(q.light[i] + \(number));
          grid.set_threadgroups_per_grid(uint3(1)); }
        [[mesh]] void meshes(mesh<V, void, 4, 2, topology::triangle> m, const object_data Payload &o [[payload]],
            constant Data &q [[buffer(0)]]) {
          const uchar order[] = {0, 1, 2, 1, 2, 3};
          m.set_primitive_count(2);
          for (uint i = 0; i < 4; ++i) { V v; v.at = float2(i & 1, i >> 1); v.position = o.corner[i]*q.light[i] + \(seed)*.002; m.set_vertex(i, v); }
          for (uint i = 0; i < 6; ++i) m.set_index(i, order[i]); }
        fragment float4 fragments(V v [[stage_in]], constant Data &q [[buffer(0)]], texture2d<float> image [[texture(0)]]) {
          constexpr sampler linear(filter::linear);
          float3 c = image.sample(linear, v.at).rgb, n = normalize(float3(v.at, \(number + 1)));
        \(lights)
          return float4(c, 1); }
        """
}

final class Work: @unchecked Sendable {
    private let lock = NSLock()
    private var jobs: [() -> Void] = [], next = 0
    private(set) var each = 0.0

    // Prepares the libraries, which is not what is measured.
    init(first: Int, mesh: Bool) {
        DispatchQueue.concurrentPerform(iterations: count) { i in
            let library = try! device.makeLibrary(source: source(first + i), options: nil)
            let job: () -> Void
            if mesh {
                let pipeline = MTLMeshRenderPipelineDescriptor()
                pipeline.objectFunction = library.makeFunction(name: "objects")
                pipeline.meshFunction = library.makeFunction(name: "meshes")
                pipeline.fragmentFunction = library.makeFunction(name: "fragments")
                pipeline.colorAttachments[0].pixelFormat = .rgba16Float
                job = { _ = try! device.makeRenderPipelineState(descriptor: pipeline, options: []) }
            } else {
                let pipeline = MTLRenderPipelineDescriptor()
                pipeline.vertexFunction = library.makeFunction(name: "vertices")
                pipeline.fragmentFunction = library.makeFunction(name: "fragments")
                pipeline.colorAttachments[0].pixelFormat = .rgba16Float
                job = { _ = try! device.makeRenderPipelineState(descriptor: pipeline) }
            }
            lock.withLock { jobs.append(job) }
        }
    }

    private func take() -> (() -> Void)? {
        lock.withLock {
            guard next < jobs.count else { return nil }
            defer { next += 1 }
            return jobs[next]
        }
    }

    // Returns the milliseconds until all are built.
    func run(threads: Int) -> Double {
        let group = DispatchGroup(), begin = DispatchTime.now().uptimeNanoseconds
        for _ in 0..<threads {
            group.enter()
            let thread = Thread { [self] in
                while let job = take() {
                    let from = DispatchTime.now().uptimeNanoseconds
                    job()
                    let time = Double(DispatchTime.now().uptimeNanoseconds - from)/1e6
                    lock.withLock { each += time/Double(count) }
                }
                group.leave()
            }
            thread.qualityOfService = .userInteractive
            thread.start()
        }
        group.wait()
        return Double(DispatchTime.now().uptimeNanoseconds - begin)/1e6
    }
}

print("\(device.name): \(count) new pipelines, ms until all are ready (each on average)")
var number = 0
for mesh in [false, true] {
    for order in [[1, 2, 4, 8], [8, 4, 2, 1]] {
        var line = mesh ? "object, mesh, fragment:" : "vertex, fragment:      "
        for threads in order {
            let work = Work(first: number, mesh: mesh)
            number += count
            let all = work.run(threads: threads)
            line += String(format: "  %d threads %4.0f (%4.1f)", threads, all, work.each)
        }
        print(line)
    }
}
