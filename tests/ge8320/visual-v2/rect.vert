#version 450
layout(push_constant) uniform Params { float offset_x; } params;
void main() {
    vec2 positions[3] = vec2[](vec2(-1.0,-1.0), vec2(3.0,-1.0), vec2(-1.0,3.0));
    gl_Position = vec4(positions[gl_VertexIndex] + vec2(params.offset_x,0.0),0.5,1.0);
}
