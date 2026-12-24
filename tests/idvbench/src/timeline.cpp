#include "timeline.hpp"

const char *Timeline::shot(int frame) {
    return frame < run ? "idle" : frame < closeUp ? "chase" : frame < spin ? "decode" : "spin";
}

static Pose lane(float angle, float radius, float moving) {
    Pose p;
    p.position = {std::cos(angle)*radius, 0, std::sin(angle)*radius};
    p.yaw = -angle; // the doll faces +Z, the lane runs counterclockwise
    p.gait = angle*radius*2.9f;
    p.stride = moving;
    return p;
}

Moment Timeline::at(double frame, V3 decoder, float decoderYaw) {
    Moment m;
    m.time = float(frame/rate);
    m.cut = frame == closeUp || frame == spin;
    const float start = run/float(rate), radius = 7.6f;
    // Ease from rest to 4.2 m/s and keep the distance continuous.
    float t = std::fmax(0, m.time-start), ramp = .7f;
    float travel = 4.2f*(t < ramp ? t*t/(2*ramp) : t-ramp*.5f);
    float moving = clamp(t/ramp, 0, 1);
    float angle = .75f + travel/radius;
    m.dolls[0] = lane(angle, radius, moving);
    m.dolls[4] = lane(angle-.62f+.10f*std::sin(m.time*.9f), radius+.25f, moving);
    m.dolls[2] = lane(3.9f+.02f*m.time, 6.6f, .15f);
    m.dolls[3] = lane(2.35f, 8.6f, 0);
    m.dolls[2].yaw += 1.4f;
    m.dolls[3].yaw += 1.4f;

    V3 front{std::sin(decoderYaw),0,std::cos(decoderYaw)}, side{front.z,0,-front.x};
    m.dolls[1].position = decoder + front*.72f;
    m.dolls[1].yaw = decoderYaw + PI;
    m.dolls[1].work = 1;
    m.decode = clamp(.18f + m.time*.055f, 0, 1);

    const V3 p = m.dolls[0].position;
    const V3 ahead{std::sin(m.dolls[0].yaw),0,std::cos(m.dolls[0].yaw)};
    if (frame >= closeUp && frame < spin) {
        float s = float((frame-closeUp)/(spin-closeUp));
        m.eye = decoder + front*(2.5f-.35f*s) + side*(1.9f-.9f*s) + V3{0,1.75f,0};
        m.target = decoder + V3{0,1.05f,0} + front*.35f;
        m.focus = length(m.eye - (m.dolls[1].position + V3{0,1.2f,0}));
        return m;
    }
    float swing = .16f*std::sin(m.time*.7f);
    if (frame >= spin) swing += 2*PI*smooth(0, 1, float((frame-spin)/(count-spin)));
    V3 back = transform(rotateY(swing), ahead*-1);
    // Look slightly inwards so that the clod stays in view during the chase.
    V3 inward = normalize(p*-1)*(frame < spin ? 1.f : 1-smooth(0, .15f, float(frame-spin)/(count-spin)));
    m.eye = p + back*4.1f - inward*1.5f + V3{0,2.35f,0};
    m.target = p + V3{0,1.05f,0} - back*.7f + inward*1.7f;
    m.focus = length(m.eye - (p + V3{0,1,0}));
    return m;
}
