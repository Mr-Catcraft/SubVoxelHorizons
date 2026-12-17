#version 450
layout(push_constant) uniform Push {
    vec2 rectMin;
    vec2 rectMax;
    vec4 bgColor;
} pc;

layout(location = 0) out vec4 outColor;

void main() {
    outColor = pc.bgColor;
}
