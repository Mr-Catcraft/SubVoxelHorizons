#version 450
layout(push_constant) uniform Push {
    vec2 rectMin;
    vec2 rectMax;
    vec4 bgColor;
} pc;

void main() {
    vec2 pos[6] = vec2[](
        vec2(pc.rectMin.x, pc.rectMin.y),
        vec2(pc.rectMax.x, pc.rectMin.y),
        vec2(pc.rectMax.x, pc.rectMax.y),
        vec2(pc.rectMin.x, pc.rectMin.y),
        vec2(pc.rectMax.x, pc.rectMax.y),
        vec2(pc.rectMin.x, pc.rectMax.y)
    );
    gl_Position = vec4(pos[gl_VertexIndex], 0.0, 1.0);
}
