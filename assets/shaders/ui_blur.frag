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

    const float w0 = 0.0545;
    const float w1 = 0.2442;
    const float w2 = 0.4026;

    vec3 sum = vec3(0.0);

    for (int y = -2; y <= 2; ++y) {
        float wy = (y == 0) ? w2 : ((y == 1 || y == -1) ? w1 : w0);
        for (int x = -2; x <= 2; ++x) {
            float wx = (x == 0) ? w2 : ((x == 1 || x == -1) ? w1 : w0);
            vec2 offset = vec2(float(x), float(y)) * texel * radius;
            sum += texture(uSceneTex, vUv + offset).rgb * (wx * wy);
        }
    }

    vec3 blurred = sum * (1.0 - darken);
    outColor = vec4(blurred, 1.0);
}
