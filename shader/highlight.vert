#version 450

layout(push_constant) uniform Push {
    mat4 viewProj;
    vec4 blockMin;
} pc;

void main() {
    vec3 corners[8] = vec3[](
        vec3(0,0,0), vec3(1,0,0), vec3(1,0,1), vec3(0,0,1),
        vec3(0,1,0), vec3(1,1,0), vec3(1,1,1), vec3(0,1,1)
    );
    int edges[24] = int[](
        0,1, 1,2, 2,3, 3,0,
        4,5, 5,6, 6,7, 7,4,
        0,4, 1,5, 2,6, 3,7
    );
    int edgeIdx = edges[gl_VertexIndex];
    vec3 local = corners[edgeIdx];

    vec3 worldMin = pc.blockMin.xyz;
    vec3 worldMax = worldMin + vec3(1.0);
    vec3 center = (worldMin + worldMax) * 0.5;
    vec3 pos = mix(worldMin, worldMax, local);
    pos = center + (pos - center) * 1.02;

    gl_Position = pc.viewProj * vec4(pos, 1.0);
}
