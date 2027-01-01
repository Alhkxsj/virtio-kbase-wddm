#version 450
void main() {
    vec2 positions[3] = vec2[](vec2(-1, -1), vec2(1, -1), vec2(-1, 1));
    gl_Position = vec4(positions[gl_VertexIndex], 0, 1);
}
