#pragma once

#include <cstdint>

#include <GLES3/gl3.h>

/// 图像的一个平面，通过PBO上传到纹理
class PlaneTexture {
public:
    /// componentCount: 每个像素的分量数，每个分量8bit。Y、U、V平面为1，UV交织平面为2
    explicit PlaneTexture(int componentCount);
    ~PlaneTexture();
    PlaneTexture(const PlaneTexture &) = delete;
    PlaneTexture &operator=(const PlaneTexture &) = delete;

    /// 尺寸变化时会重建纹理。width/height: 平面自身的像素尺寸
    bool upload(const uint8_t *data, int linesize, int width, int height);

    void bind(int textureUnit) const;

private:
    const int componentCount;
    GLuint buffer = 0;
    GLuint texture = 0;
    int width = 0;
    int height = 0;
    GLsizeiptr bufferSize = 0;
};
