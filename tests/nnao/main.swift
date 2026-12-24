import Foundation
// nnao SHADERS LIVE_WEIGHTS TESTS [--time]: accuracy of the shipped and the faster NNAO, and their GPU time.
// The faster one is in Live.metal, the shipped one it replaced in Shipped.metal.
let a = CommandLine.arguments, timing = a.contains("--time")
func text(_ path: String) -> String {
    try! String(contentsOfFile: path, encoding: .utf8).split(separator: "\n", omittingEmptySubsequences: false)
        .filter { !$0.hasPrefix("#include") }.joined(separator: "\n")
}
let start = """
#define IDV_LIVE
#include <metal_stdlib>
using namespace metal;
struct present_data { float4 position [[position]]; float2 uv [[user(coord)]]; };
[[vertex]] present_data vs_present_quad(ushort id [[vertex_id]]) {
    float2 uv = float2((id << 1) & 2, id & 2);
    return {float4(uv*float2(2,-2) + float2(-1,1), 0, 1), uv};
}

"""
let files = [a[1]+"/SSAO.metal", a[2], a[1]+"/Anime.metal", a[1]+"/Occlusion.metal", a[1]+"/Live.metal", a[3]+"/Shipped.metal", a[3]+"/Reference.metal"]
let shaders = Shaders(library: try! device.makeLibrary(source: start + files.map(text).joined(separator: "\n"), options: nil))

let color = texture(.bgra8Unorm), result = texture(.r32Float, shared: true)
let normals = texture(.rgba16Float), map = texture(.r16Float)
let reference = texture(.r32Float, 1, 1), small = texture(.rgba16Float, (width+1)/2, (height+1)/2), packed = texture(.rgba16Float)
let geometry = shaders.state("shipped_geometry", .rgba16Float), occlusion = shaders.state("shipped_occlusion", .r16Float)
let fastReference = shaders.state("idv_fast_reference", .r32Float), fastGeometry = shaders.state("idv_fast_geometry", .rgba16Float)
let fastOcclusion = shaders.state("idv_fast_occlusion", .rgba16Float)
let shade = ["shipped_nnao", "idv_nnao"].map { (blend: shaders.state($0, .bgra8Unorm, multiply: true), factor: shaders.state($0, .r32Float)) }
let truth = shaders.state("reference_nnao", .r32Float)

let names = ["shipped", "faster"]
var times: [[Double]] = [[], []]
print("mean difference from the average of all sixteen phases, 0-255 scale")
for frame in [60, 240, 420, 540] {
    let depth = depthTexture("\(a[3])/frames/\(frame).depth")
    let before = [[Pass(state: geometry, target: normals, sources: [depth]), Pass(state: occlusion, target: map, sources: [normals])],
                  [Pass(state: fastReference, target: reference, sources: [depth]),
                   Pass(state: fastGeometry, target: small, sources: [depth, reference]),
                   Pass(state: fastOcclusion, target: packed, sources: [depth, reference, small])]]
    let sources = [[normals, map], [packed]]
    run(before[0] + [Pass(state: truth, target: result, sources: [normals])])
    let expected = floats(result)
    var line = "frame \(frame)"
    for v in 0..<2 {
        run(before[v] + [Pass(state: shade[v].factor, target: result, sources: sources[v])])
        let error = zip(floats(result), expected).reduce(Float(0)) { $0 + abs($1.0-$1.1) }/Float(expected.count)*255
        line += String(format: "   %@ %.3f", names[v], error)
    }
    print(line)
    // Taking turns keeps the clock speed the same for both.
    if timing { for i in 0..<140 { for v in 0..<2 {
        let ms = run(before[v] + [Pass(state: shade[v].blend, target: color, sources: sources[v], load: true)])
        if i >= 40 { times[v].append(ms) }
    } } }
}
if timing { for v in 0..<2 {
    let t = times[v].sorted()
    print(String(format: "%@ median %.2f  p10 %.2f  p90 %.2f ms on %@", names[v], t[t.count/2], t[t.count/10], t[t.count*9/10], device.name))
} }
