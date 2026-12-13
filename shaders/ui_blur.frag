#version 450

layout(binding = 0) uniform sampler2D uSceneTex;

layout(push_constant) uniform Push {
    vec4 params;
} pc;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec2 texel = pc.params.xy;
    float radius = pc.params.z;
    float darken = pc.params.w;

    vec3 sum = vec3(0.0);
    float totalWeight = 0.0;

    for (int y = -4; y <= 4; ++y) {
        for (int x = -4; x <= 4; ++x) {
            float fx = float(x);
            float fy = float(y);
            float dist2 = fx * fx + fy * fy;
            float w = exp(-dist2 / (2.0 * radius * radius));
            vec2 offset = vec2(fx, fy) * texel * radius;
            sum += texture(uSceneTex, clamp(vUv + offset, vec2(0.001), vec2(0.999))).rgb * w;
            totalWeight += w;
        }
    }

    vec3 blurred = sum / max(totalWeight, 0.0001);
    blurred *= (1.0 - darken);
    outColor = vec4(blurred, 1.0);
}
