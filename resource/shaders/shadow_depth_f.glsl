// Phase 2 Real-Time Shadow Depth Fragment Shader with Alpha Cutout (0BSD)
uniform sampler2D u_albedoTex;
uniform int u_alphaTest;   // 1 = discard transparent pixels (grates/railings)
uniform int u_isPaletted;  // 1 = GL_R8 index texture where index 0 is transparent

in vec2 v_uv;

void main(void)
{
    if (u_alphaTest != 0)
    {
        vec4 s = texture(u_albedoTex, v_uv);
        if (u_isPaletted != 0)
        {
            if (s.r < 0.002)
                discard;
        }
        else
        {
            if (s.a < 0.25)
                discard;
        }
    }
    // Depth is written automatically to the depth attachment.
}
