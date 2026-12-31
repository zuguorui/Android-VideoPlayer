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
// 视频是HLG，但窗口是PQ
uniform bool hlg_to_pq;

in vec2 TexCoord;
out vec4 FragColor;

// HLG只有相对亮度，转换成绝对亮度时，按BT.2100的参考显示器处理：峰值1000nit，系统gamma为1.2
const float HLG_PEAK_NITS = 1000.0f;
const float HLG_GAMMA = 1.2f;
const float PQ_PEAK_NITS = 10000.0f;

// HLG信号 -> 场景线性光，范围都是[0, 1]
vec3 hlg_inverse_oetf(vec3 v) {
    const float a = 0.17883277f;
    const float b = 0.28466892f;
    const float c = 0.55991073f;
    return mix(v * v / 3.0f, (exp((v - c) / a) + b) / 12.0f, step(0.5f, v));
}

// 场景线性光 -> 显示亮度，单位nit
vec3 hlg_ootf(vec3 scene) {
    float y = dot(scene, vec3(0.2627f, 0.6780f, 0.0593f));
    return HLG_PEAK_NITS * pow(max(y, 1e-6f), HLG_GAMMA - 1.0f) * scene;
}

// 显示亮度，单位nit -> PQ信号
vec3 pq_inverse_eotf(vec3 nits) {
    const float m1 = 0.1593017578125f;
    const float m2 = 78.84375f;
    const float c1 = 0.8359375f;
    const float c2 = 18.8515625f;
    const float c3 = 18.6875f;
    vec3 p = pow(clamp(nits / PQ_PEAK_NITS, 0.0f, 1.0f), vec3(m1));
    return pow((c1 + c2 * p) / (1.0f + c3 * p), vec3(m2));
}

void main() {
    vec3 rgb = texture(tex, crop.xy + TexCoord * crop.zw).rgb;
    if (hlg_to_pq) {
        rgb = pq_inverse_eotf(hlg_ootf(hlg_inverse_oetf(clamp(rgb, 0.0f, 1.0f))));
    }
    FragColor = vec4(rgb, 1.0f);
}
)";

static const char *subtitle_vert_code = R"(#version 300 es

layout (location = 0) in vec2 aPos;
layout (location = 1) in vec2 aTexCoord;
layout (location = 2) in vec4 aColor;

out vec2 TexCoord;
out vec4 Color;

void main() {
    gl_Position = vec4(aPos, 0.0f, 1.0f);
    TexCoord = aTexCoord;
    Color = aColor;
}
)";

// 输出预乘透明度的颜色
static const char *subtitle_frag_code = R"(#version 300 es

precision highp float;

uniform sampler2D tex;
// 纹理只有透明度，颜色来自顶点；否则纹理是预乘的RGBA
uniform bool alpha_only;
// 窗口的色彩空间，0：sRGB，1：BT.2020 PQ，2：BT.2020 HLG
uniform int output_mode;

in vec2 TexCoord;
in vec4 Color;
out vec4 FragColor;

// 字幕的白色在HDR画面里的亮度，BT.2408的参考白
const float WHITE_NITS = 203.0f;
const float HLG_PEAK_NITS = 1000.0f;
const float HLG_GAMMA = 1.2f;
const float PQ_PEAK_NITS = 10000.0f;

// 列主序
const mat3 BT709_TO_BT2020 = mat3(
    0.6274f, 0.0691f, 0.0164f,
    0.3293f, 0.9195f, 0.0880f,
    0.0433f, 0.0114f, 0.8956f);

vec3 srgb_eotf(vec3 v) {
    return mix(v / 12.92f, pow((v + 0.055f) / 1.055f, vec3(2.4f)), step(0.04045f, v));
}

vec3 pq_inverse_eotf(vec3 nits) {
    const float m1 = 0.1593017578125f;
    const float m2 = 78.84375f;
    const float c1 = 0.8359375f;
    const float c2 = 18.8515625f;
    const float c3 = 18.6875f;
    vec3 p = pow(clamp(nits / PQ_PEAK_NITS, 0.0f, 1.0f), vec3(m1));
    return pow((c1 + c2 * p) / (1.0f + c3 * p), vec3(m2));
}

// 显示亮度 -> HLG信号，是hlg_ootf和hlg_inverse_oetf的逆运算
vec3 hlg_from_nits(vec3 nits) {
    const float a = 0.17883277f;
    const float b = 0.28466892f;
    const float c = 0.55991073f;
    vec3 display = nits / HLG_PEAK_NITS;
    float y = dot(display, vec3(0.2627f, 0.6780f, 0.0593f));
    vec3 scene = clamp(display * pow(max(y, 1e-6f), (1.0f - HLG_GAMMA) / HLG_GAMMA), 0.0f, 1.0f);
    return mix(sqrt(3.0f * scene), a * log(max(12.0f * scene - b, 1e-6f)) + c, step(1.0f / 12.0f, scene));
}

void main() {
    vec4 texel = texture(tex, TexCoord);
    float alpha = alpha_only ? Color.a * texel.r : texel.a;
    if (alpha <= 0.0f) {
        discard;
    }
    vec3 rgb = alpha_only ? Color.rgb : clamp(texel.rgb / alpha, 0.0f, 1.0f);
    if (output_mode != 0) {
        vec3 nits = BT709_TO_BT2020 * srgb_eotf(rgb) * WHITE_NITS;
        rgb = output_mode == 1 ? pq_inverse_eotf(nits) : hlg_from_nits(nits);
    }
    FragColor = vec4(rgb * alpha, alpha);
}
)";
