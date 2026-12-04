#version 330
#extension GL_ARB_separate_shader_objects : require

// BitClient: block-atlas texel x vertex colour; cut-out texels (leaves, glass rims, carpet holes) dropped.

layout (location = 0) out vec4 color;

uniform sampler2D u_Texture;

layout (location = 0) in vec2 v_TexCoord;
layout (location = 1) in vec4 v_Color;

void main() {
    vec4 tex = texture(u_Texture, v_TexCoord);
    if (tex.a < 0.1) discard;
    color = tex * v_Color;
}
