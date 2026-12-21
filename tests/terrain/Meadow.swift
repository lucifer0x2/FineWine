import simd

private let up = V3(0,1,0)
private func radial(_ angle: Float) -> V3 { V3(cos(angle), 0, sin(angle)) }

// Two travelling waves, with the same phase at every joint of a plant.
private func bend(_ p: V3, _ amplitude: Float) -> V4 {
    let a = -3.9*p.x - 2.7*p.z
    let b = -7.2*p.x + 4.8*p.z
    return amplitude * V4(cos(a), sin(a), 0.28*cos(b), 0.28*sin(b))
}

extension Mesh {
    // A folded strip gives leaves and petals a central vein and a curved profile.
    private mutating func leaf(_ root: V3, axis: V3, side: V3, arch: V3, width: Float,
                               material: Float, start: V4, end: V4) {
        let base = vertices.count
        let petal = material >= 6
        let steps = petal ? 14 : 12
        for j in 0...steps {
            let t = Float(j)/Float(steps)
            let shape = petal ? pow(max(0,sin(pow(t,1.45)*Float.pi)),0.48)*0.97+0.03 : sin(t*Float.pi)*0.97+0.03
            let center = root + axis*t + arch*(4*t*(1-t))
            let flex = start + (end-start)*(t*t)
            for k in -2...2 {
                let u = Float(k)*0.5
                let fold = petal ? 0.38*u*u + 0.14*u*sin(11*t+root.x*84) : 0.30*abs(u) + 0.19*u*sin(6*t+root.z*35)
                let p = center + (side*u + up*fold)*(width*shape)
                vertices.append(Vertex(point: V4(p, material + t*0.85), normal: V4(0,0,0,u), flex: flex))
            }
            if j == 0 { continue }
            for a in (base+j*5-5)...(base+j*5-2) {
                triangle(a, a+1, a+5)
                triangle(a+1, a+6, a+5)
            }
        }
    }

    private mutating func grass(_ root: V3, _ height: Float, _ angle: Float, _ seed: inout Seed) {
        let direction = radial(angle)
        let lean = direction * (height * (0.17 + seed.next()*0.82))
        let width = 0.002 + seed.next()*0.0055
        let droop = pow(seed.next(),3)*0.69
        let tint = seed.next()*0.23
        let flex = bend(root, height*0.33)
        let base = vertices.count
        for j in 0...7 {
            let t = Float(j)/7
            let center = root + up*(height*t*(1.25-0.25*t-droop*t*t)) + lean*(t*t)
            let side = radial(angle + 1.57 + t*(0.36+droop*3)) * (width*(1.02-t*t))
            for u: Float in [-1,1] {
                vertices.append(Vertex(point: V4(center+u*side, 4 + tint + t*0.72), normal: V4(0,0,0,u), flex: flex*(t*t)))
            }
            let a = base + 2*j
            if j > 0 {
                triangle(a-2,a-1,a)
                triangle(a-1,a+1,a)
            }
        }
    }

    private mutating func flower(_ root: V3, _ height: Float, _ angle: Float, _ kind: Int, _ seed: inout Seed) {
        let stalk = up*height + radial(angle)*(height*0.25)
        let flex = bend(root, height*0.20)
        let bow = radial(angle+1.95)*(0.025+seed.next()*0.042)
        func position(_ t: Float) -> V3 { root + stalk*t + bow*(4*t*(1-t)) }
        stem(position, flex, 0.0045, 5.45)
        for j in 1...3 {
            let t = Float(j)/6, dir = radial(angle+Float(j)*2.4)
            leaf(position(t), axis: dir*0.13 + up*0.058, side: cross(up,dir), arch: up*0.034,
                 width: 0.035, material: 5, start: flex*(t*t), end: flex*(t*t+0.16))
        }

        let center = root + stalk
        let axis = normalize(up + V3(0.50*cos(angle),0,0.37+0.58*sin(angle)))
        let u = normalize(cross(axis,V3(0,0,1))), v = cross(axis,u)
        let petals = [29,8,5][kind]
        let radius = (0.052+seed.next()*0.043) * (kind == 2 ? 0.8 : 1)
        for i in 0..<petals {
            let a = Float(i)*2*Float.pi/Float(petals) + angle + seed.next()*0.065
            let dir = cos(a)*u + sin(a)*v
            let lift: Float = (kind == 0 ? (i%2 == 0 ? -0.16 : 0.07) : 0.38) + seed.next()*0.31
            leaf(center, axis: (dir + axis*lift)*radius*(0.82+seed.next()*0.31), side: cross(dir,axis), arch: axis*(-0.11*radius),
                 width: radius*(kind == 0 ? 3.25 : 2.7)/Float(petals), material: Float(6+kind), start: flex, end: flex)
        }
        // Individual florets follow a golden-angle spiral on a domed receptacle.
        let count = kind == 0 ? 119 : 53
        for i in 0..<count {
            let r = sqrt(Float(i)/Float(count)), a = Float(i)*2.399963
            let d = u*cos(a)+v*sin(a)
            let p = center + radius*(d*r*0.295+axis*(0.18-0.12*r*r))
            let b = vertices.count
            let tip = p + radius*(axis+d*r*0.45)*(0.048+seed.next()*0.05)
            vertices.append(Vertex(point: V4(tip,9.96), flex: flex))
            for j in 0..<5 {
                let t = Float(j)*1.256637
                let q = p + (u*cos(t)+v*sin(t))*radius*(kind == 0 ? 0.037 : 0.055)
                vertices.append(Vertex(point: V4(q,9.05+seed.next()*0.33), flex: flex))
            }
            for j in 0..<5 { triangle(b,b+1+j,b+1+(j+1)%5) }
        }
    }

    private mutating func stem(_ path: (Float) -> V3, _ flex: V4, _ width: Float, _ material: Float) {
        for j in 0...12 {
            let t = Float(j)/12, center = path(t), b = vertices.count
            for k in 0..<6 {
                let p = center + radial(Float(k)*Float.pi/3)*width*(1-0.45*t)
                vertices.append(Vertex(point: V4(p,material), flex: flex*(t*t)))
            }
            if j > 0 {
                for k in 0..<6 {
                    let x = b+k, y = b+(k+1)%6
                    triangle(x-6,y-6,x)
                    triangle(y-6,y,x)
                }
            }
        }
    }

    // Three folded, notched leaflets on each wood sorrel petiole.
    private mutating func sorrel(_ root: V3, _ angle: Float, _ seed: inout Seed) {
        let reach = radial(angle)*(0.035+seed.next()*0.1) + up*(0.097+seed.next()*0.17)
        let tip = root+reach, flex = bend(root,reach.y*0.19)
        stem({ root+reach*$0 },flex,0.0026,5.38)
        let size = 0.042+seed.next()*0.066
        for j in 0..<3 {
            let a = angle + Float(j)*2.0944
            let dir = radial(a), side = cross(up,dir)
            let slope = 0.16+seed.next()*0.62
            let b = vertices.count
            for k in 0...13 {
                let t = Float(k)/13
                let w = 0.014+0.59*sqrt(max(0,sin(pow(t,1.3)*Float.pi)))
                for i in -5...5 {
                    let u = Float(i)*0.2
                    let notch = pow(t,4)*(0.19*exp(-u*u*12)+0.19*u*u)
                    let lift = t*(slope-t*0.65)+w*(0.38*abs(u)+0.19*u*sin(a*24))
                    let p = tip+size*(dir*(t-notch)+side*w*u+up*lift)
                    vertices.append(Vertex(point: V4(p,10+t*0.96),normal: V4(0,0,0,u),flex: flex))
                    if i > -5 && k > 0 {
                        let n = b + k*11+i+5
                        triangle(n-12,n-11,n-1)
                        triangle(n-11,n,n-1)
                    }
                }
            }
        }
    }

    private mutating func seedHead(_ root: V3, _ angle: Float, _ seed: inout Seed) {
        let height = 0.31 + seed.next()*0.30
        let lean = radial(angle)*height*0.38, flex = bend(root,height*0.31)
        func point(_ t: Float) -> V3 { root+up*(height*t)+lean*t*t }
        stem(point,flex,0.002,12.3)
        for i in 0..<24 {
            let t = 0.75+Float(i)/96
            let dir = radial(angle+Float(i)*2.4)
            let length = 0.65+seed.next()*0.42
            let axis = (dir*0.014+up*0.026+lean*0.092)*length
            let p = point(t)
            let sway = flex*t*t
            let side = cross(dir,up)
            let b = vertices.count
            for (j, d) in [p,p+axis*0.55-side*0.004,p+axis*0.55+side*0.004,p+axis].enumerated() {
                vertices.append(Vertex(point: V4(d,j == 0 ? 12.1 : 12.72),flex: sway))
            }
            triangle(b,b+1,b+2)
            triangle(b+1,b+3,b+2)
            vertices.append(Vertex(point: V4(p+axis*1.85,12.91),flex: sway))
            vertices.append(Vertex(point: V4(p+axis+side*0.0011,12.7),flex: sway))
            triangle(b+3,b+4,b+5)
        }
    }

    mutating func plantMeadow(height: (Float,Float) -> Float, seed: inout Seed) {
        let patches = [V2(-0.94,-0.25), V2(-0.26,-0.54), V2(0.36,-0.26),
                       V2(0.91,0.12), V2(0.38,0.53), V2(-0.86,0.42)]
        // Feathered fern fronds with paired leaflets and a shared moving rachis.
        for patch in [V2(-0.93,0.02), V2(0.48,0.38), V2(0.8,-0.32)] {
            for k in 0..<7 {
                let a = Float(k)*2.4 + seed.next()*0.5
                let dir = radial(a), side = cross(up,dir)
                let root = V3(patch.x,height(patch.x,patch.y)-0.032,patch.y)
                let reach = dir*(0.24+seed.next()*0.21) + up*(0.11+seed.next()*0.25)
                let arch = up*0.20, flex = bend(root,0.075)
                leaf(root,axis: reach,side: side,arch: arch,width: 0.006,material: 5,start: .zero,end: flex)
                for j in 2...15 {
                    let t = Float(j)/16
                    let p = root + reach*t + arch*(4*t*(1-t))
                    for sign: Float in [-1,1] {
                        let width = sin(t*Float.pi)*0.085+0.020
                        let axis = (side*sign+dir*0.55+up*0.18)*width
                        leaf(p,axis: axis,side: dir,arch: up*0.017,width: 0.012,
                             material: 5,start: flex*t*t,end: flex*t*t+bend(p,0.011))
                    }
                }
            }
        }
        for (i, patch) in patches.enumerated() {
            for j in 0..<174 {
                let angle = seed.next()*2*Float.pi
                let radius = sqrt(seed.next())*(j < 6 ? 0.26 : 0.42)
                let x = patch.x + radius*cos(angle), z = patch.y + radius*sin(angle)*0.83
                let y = height(x,z)
                if y < 0.32 || length(V2(x+0.35,z-0.26)) < 0.34 { continue }
                let root = V3(x,y-0.028,z)
                let h = (0.118+seed.next()*0.22)*(1-radius*1.28)
                for _ in 0..<9 {
                    grass(root, h*(0.66+seed.next()*0.52), seed.next()*6.28, &seed)
                }
                if j < 6 {
                    for k in 0..<6 {
                        let dir = radial(angle+Float(k)*2.4)
                        leaf(root, axis: dir*(0.12+seed.next()*0.13) + up*(0.06+seed.next()*0.11),
                             side: cross(dir,up), arch: up*0.078, width: 0.035+seed.next()*0.027,
                             material: 5, start: .zero, end: bend(root,0.035))
                    }
                }
                if j < [3,4,2,3,2,1][i] {
                    flower(root, (i < 4 ? 0.34 : 0.24)+seed.next()*0.22, angle, [0,2,1,0,2,1][i], &seed)
                }
            }
        }

        for patch in [V2(-1.07,0.45),V2(0.14,0.69),V2(0.94,0.40),V2(-0.25,-0.76),V2(1.14,-0.18)] {
            for _ in 0..<24 {
                let a = seed.next()*6.2832, r = sqrt(seed.next())*0.24
                let x = patch.x+r*cos(a), z = patch.y+r*sin(a)
                let y = height(x,z)
                if y > 0.21 { sorrel(V3(x,y-0.018,z),a,&seed) }
            }
        }
        for patch in patches {
            for _ in 0..<8 {
                let x = patch.x+seed.next()*0.36-0.18, z = patch.y+seed.next()*0.36-0.18
                seedHead(V3(x,height(x,z)-0.029,z),seed.next()*6.2832,&seed)
            }
        }
    }
}
