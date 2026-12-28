//
// Created by 祖国瑞 on 2022/12/7.
//

#pragma once

static const char *texture_vert_code = R"(#version 300 es

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec2 aTexCoord;

out vec2 TexCoord;

void main() {
    gl_Position = vec4(aPos, 1.0f);
    TexCoord = aTexCoord;
}
)";

static const char *render_yuv420p_frag_code = R"(#version 300 es

precision highp float;

uniform sampler2D y_tex;
uniform sampler2D u_tex;
uniform sampler2D v_tex;

uniform mat3 yuv2rgb;
uniform vec3 yuv_offset;

in vec2 TexCoord;
out vec4 FragColor;

void main() {
    vec3 yuv = vec3(texture(y_tex, TexCoord).r, texture(u_tex, TexCoord).r, texture(v_tex, TexCoord).r);
    FragColor = vec4(yuv2rgb * (yuv - yuv_offset), 1.0f);
}
)";

// nv12和nv21共用，nv21先v后u，通过swap_uv区分
static const char *render_semi_planar_frag_code = R"(#version 300 es

precision highp float;

uniform sampler2D y_tex;
uniform sampler2D uv_tex;

uniform bool swap_uv;
uniform mat3 yuv2rgb;
uniform vec3 yuv_offset;

in vec2 TexCoord;
out vec4 FragColor;

void main() {
    vec2 uv = texture(uv_tex, TexCoord).rg;
    if (swap_uv) {
        uv = uv.gr;
    }
    vec3 yuv = vec3(texture(y_tex, TexCoord).r, uv);
    FragColor = vec4(yuv2rgb * (yuv - yuv_offset), 1.0f);
}
)";

// 直接采样硬件解码器输出的图像，YUV转RGB由GPU驱动根据图像自带的色彩信息完成
static const char *render_oes_frag_code = R"(#version 300 es
#extension GL_OES_EGL_image_external_essl3 : require

precision highp float;

uniform samplerExternalOES tex;
// 有效画面在buffer中的范围：x, y, width, height，已归一化
uniform vec4 crop;

in vec2 TexCoord;
out vec4 FragColor;

void main() {
    FragColor = vec4(texture(tex, crop.xy + TexCoord * crop.zw).rgb, 1.0f);
}
)";
