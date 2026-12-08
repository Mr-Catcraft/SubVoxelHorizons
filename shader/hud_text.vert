#version 450
layout(push_constant) uniform Push {
    vec2 rectMin;
    vec2 rectMax;
} pc;

layout(location = 0) out vec2 vUv;

void main() {
    vec2 pos[6] = vec2[](
        vec2(pc.rectMin.x, pc.rectMin.y),
        vec2(pc.rectMax.x, pc.rectMin.y),
        vec2(pc.rectMax.x, pc.rectMax.y),
        vec2(pc.rectMin.x, pc.rectMin.y),
        vec2(pc.rectMax.x, pc.rectMax.y),
        vec2(pc.rectMin.x, pc.rectMax.y)
    );
    vec2 uvs[6] = vec2[](
        vec2(0.0, 0.0),
        vec2(1.0, 0.0),
        vec2(1.0, 1.0),
        vec2(0.0, 0.0),
        vec2(1.0, 1.0),
        vec2(0.0, 1.0)
    );
    vUv = uvs[gl_VertexIndex];
    gl_Position = vec4(pos[gl_VertexIndex], 0.0, 1.0);
}
