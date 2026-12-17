#version 450

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D hdrTex;
layout(set = 0, binding = 1) uniform sampler2D bloomTex;

layout(push_constant) uniform PushConstants {
    vec4 params;
} pc;

vec3 tonemap(vec3 x) {
    const float knee = 0.75;
    vec3 low = min(x, vec3(knee));
    vec3 high = max(x - knee, vec3(0.0));
    return low + high / (1.0 + high * 2.0);
}

void main() {
    vec3 color = texture(hdrTex, vUv).rgb;
    vec3 bloom = texture(bloomTex, vUv).rgb;

    color += bloom * pc.params.y;
    color *= pc.params.x;

    color = tonemap(color);

    vec2 q = vUv - vec2(0.5);
    float vig = 1.0 - smoothstep(0.25, 0.85, length(q));
    color *= mix(1.0, vig, pc.params.z);

    float luma = dot(color, vec3(0.2126, 0.7152, 0.0722));
    color = mix(vec3(luma), color, pc.params.w);

    outColor = vec4(clamp(color, 0.0, 1.0), 1.0);
}
