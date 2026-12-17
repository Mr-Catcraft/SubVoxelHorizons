#version 450

layout(push_constant) uniform Push {
    mat4 viewProj;
    vec4 sunDirAndAmbient;
} pc;

layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec3 vColor;

layout(location = 0) out vec4 outColor;

void main() {
    vec3 N = normalize(vNormal);
    vec3 L = normalize(pc.sunDirAndAmbient.xyz);
    float ndotl = max(dot(N, L), 0.0);
    float ambient = pc.sunDirAndAmbient.w;
    float shade = ambient + (1.0 - ambient) * ndotl;
    outColor = vec4(vColor * shade, 1.0);
}
