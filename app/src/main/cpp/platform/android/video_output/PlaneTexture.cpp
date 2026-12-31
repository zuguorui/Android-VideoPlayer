#include "PlaneTexture.h"

#include <cstring>

#include "platform/Log.h"

#define TAG "PlaneTexture"

PlaneTexture::PlaneTexture(int componentCount) : componentCount(componentCount) {
    glGenBuffers(1, &buffer);
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
}

PlaneTexture::~PlaneTexture() {
    glDeleteBuffers(1, &buffer);
    glDeleteTextures(1, &texture);
}

static GLenum pixelFormat(int componentCount) {
    return componentCount == 1 ? GL_RED : componentCount == 2 ? GL_RG : GL_RGBA;
}

static GLint internalFormat(int componentCount) {
    return componentCount == 1 ? GL_R8 : componentCount == 2 ? GL_RG8 : GL_RGBA8;
}

bool PlaneTexture::upload(const uint8_t *data, int linesize, int newWidth, int newHeight) {
    if (!data || newWidth <= 0 || newHeight <= 0) {
        return false;
    }
    const GLenum format = pixelFormat(componentCount);
    const int rowBytes = newWidth * componentCount;
    // 解码器输出的每一行末尾通常有填充，跨度合适时整块拷贝，由GL跳过填充部分
    const bool copyWhole = linesize >= rowBytes && linesize % componentCount == 0;
    const int stride = copyWhole ? linesize : rowBytes;
    const GLsizeiptr size = (GLsizeiptr) stride * (newHeight - 1) + rowBytes;

    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, buffer);
    if (size != bufferSize) {
        glBufferData(GL_PIXEL_UNPACK_BUFFER, size, nullptr, GL_STREAM_DRAW);
        bufferSize = size;
    }
    // INVALIDATE让驱动可以直接换一块内存，不需要等GPU用完上一帧
    auto *dst = (uint8_t *) glMapBufferRange(GL_PIXEL_UNPACK_BUFFER, 0, size,
                                             GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT);
    if (!dst) {
        LOGE(TAG, "map buffer failed, err = 0x%x", glGetError());
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
        return false;
    }
    if (copyWhole) {
        memcpy(dst, data, size);
    } else {
        // linesize可能为负，表示图像上下颠倒存放
        for (int i = 0; i < newHeight; i++) {
            memcpy(dst + (GLsizeiptr) i * stride, data + (GLsizeiptr) i * linesize, rowBytes);
        }
    }
    glUnmapBuffer(GL_PIXEL_UNPACK_BUFFER);

    glBindTexture(GL_TEXTURE_2D, texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, stride / componentCount);
    if (newWidth != width || newHeight != height) {
        width = newWidth;
        height = newHeight;
        glTexImage2D(GL_TEXTURE_2D, 0, internalFormat(componentCount), width, height, 0, format, GL_UNSIGNED_BYTE,
                     nullptr);
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, format, GL_UNSIGNED_BYTE, nullptr);
    }
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    return true;
}

void PlaneTexture::bind(int textureUnit) const {
    glActiveTexture(GL_TEXTURE0 + textureUnit);
    glBindTexture(GL_TEXTURE_2D, texture);
}
