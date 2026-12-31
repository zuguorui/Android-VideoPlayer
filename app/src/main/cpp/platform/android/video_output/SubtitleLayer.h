#pragma once

#include <memory>

#include <GLES3/gl3.h>

#include "PlaneTexture.h"
#include "RenderProgram.h"
#include "subtitle/SubtitleOverlay.h"

extern "C" {
#include "FFmpeg/libavutil/pixfmt.h"
}

/// 把字幕叠加到已经画好的视频上。所有方法都必须在GL线程调用。
class SubtitleLayer {
public:
    /// outputTrc: 窗口的传输特性，HDR窗口需要转换字幕的颜色
    explicit SubtitleLayer(AVColorTransferCharacteristic outputTrc);
    ~SubtitleLayer();
    SubtitleLayer(const SubtitleLayer &) = delete;
    SubtitleLayer &operator=(const SubtitleLayer &) = delete;

    /// left, top, width, height是视频画面的显示区域，原点在屏幕左上角
    void draw(const std::shared_ptr<const SubtitleOverlay> &overlay, int left, int top, int width, int height,
              int screenWidth, int screenHeight);

private:
    struct Vertex {
        float x, y;
        float u, v;
        uint8_t color[4];
    };

    int outputMode = 0;
    RenderProgram renderProgram;
    /// 只有透明度的图集和RGBA图集各用一个纹理
    PlaneTexture alphaTexture{1};
    PlaneTexture rgbaTexture{4};
    GLuint VAO = 0, VBO = 0;
    /// 已经上传到纹理的字幕，画面没有变化时不重复上传
    std::shared_ptr<const SubtitleOverlay> uploaded;
};
