// Phase 2 Real-Time Shadow Depth Vertex Shader (0BSD)
in vec3 a_pos;
in vec2 a_uv;

uniform mat4 u_lightViewProj;

out vec2 v_uv;

void main(void)
{
    v_uv = a_uv;
    gl_Position = u_lightViewProj * vec4(a_pos, 1.0);
}
