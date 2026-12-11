#version 450

layout(push_constant) uniform PushConstants {
    mat4 invViewProj;
    vec4 camPos;
    vec4 sunDir;
} pc;

layout(location = 0) in vec2 vNdc;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 world = pc.invViewProj * vec4(vNdc, 1.0, 1.0);
    vec3 dir = normalize(world.xyz / world.w - pc.camPos.xyz);

    vec3 zenithColor  = vec3(0.08, 0.24, 0.58);
    vec3 horizonColor = vec3(0.48, 0.66, 0.88);

    float horizonBlend = smoothstep(-0.1, 0.3, dir.y);
    vec3 skyColor = mix(horizonColor, zenithColor, horizonBlend);

    float sunAmt = max(dot(dir, normalize(pc.sunDir.xyz)), 0.0);
    vec3 sunColor = vec3(1.0, 0.9, 0.7);
    skyColor += sunColor * pow(sunAmt, 64.0) * 0.55;
    skyColor += sunColor * pow(sunAmt, 4.0) * 0.06;

    outColor = vec4(skyColor, 1.0);
}
