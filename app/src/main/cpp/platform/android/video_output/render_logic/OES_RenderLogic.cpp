#include "OES_RenderLogic.h"

#include <utility>

#include <GLES2/gl2ext.h>
#include <android/hardware_buffer.h>

#include "platform/Log.h"
#include "platform/android/video_output/ShaderScripts.h"

#define TAG "OES_RenderLogic"

namespace {
    /// 这些都是扩展函数，需要在运行时获取
    struct ExtFunctions {
        PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC getNativeClientBuffer;
        PFNEGLCREATEIMAGEKHRPROC createImage;
        PFNEGLDESTROYIMAGEKHRPROC destroyImage;
        PFNGLEGLIMAGETARGETTEXTURE2DOESPROC imageTargetTexture2D;

        ExtFunctions() {
            getNativeClientBuffer = (PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC) eglGetProcAddress("eglGetNativeClientBufferANDROID");
            createImage = (PFNEGLCREATEIMAGEKHRPROC) eglGetProcAddress("eglCreateImageKHR");
            destroyImage = (PFNEGLDESTROYIMAGEKHRPROC) eglGetProcAddress("eglDestroyImageKHR");
            imageTargetTexture2D = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC) eglGetProcAddress("glEGLImageTargetTexture2DOES");
        }

        bool isAvailable() const {
            return getNativeClientBuffer && createImage && destroyImage && imageTargetTexture2D;
        }
    };

    const ExtFunctions &ext() {
        static const ExtFunctions functions;
        return functions;
    }
}

OES_RenderLogic::OES_RenderLogic(std::shared_ptr<HWImageReader> reader, bool hlgToPq)
        : reader(std::move(reader)), hlgToPq(hlgToPq) {
    if (!ext().isAvailable()) {
        LOGE(TAG, "EGL image extensions are not available");
        return;
    }
    if (!renderProgram.compile(texture_vert_code, render_oes_frag_code)) {
        LOGE(TAG, "compile program failed");
        return;
    }
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_EXTERNAL_OES, texture);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_EXTERNAL_OES, 0);
}

OES_RenderLogic::~OES_RenderLogic() {
    glDeleteTextures(1, &texture);
    // 等GPU用完再归还图像
    glFinish();
    releaseImage(previous);
    releaseImage(current);
}

const char *OES_RenderLogic::name() {
    return "OES_RenderLogic";
}

bool OES_RenderLogic::isReady() {
    return reader && texture && renderProgram.isReady();
}

void OES_RenderLogic::releaseImage(HWImage &image) {
    if (image.eglImage != EGL_NO_IMAGE_KHR) {
        ext().destroyImage(eglGetCurrentDisplay(), image.eglImage);
    }
    if (image.image) {
        AImage_delete(image.image);
    }
    image = HWImage();
}

bool OES_RenderLogic::update(const FrameWrapper *frame) {
    // 先归还上一张，保证同时持有的图像不超过限制
    releaseImage(previous);

    HWImage next;
    next.image = reader->acquire((AVMediaCodecBuffer *) frame->frame()->data[3], frame->pts());
    if (!next.image) {
        return false;
    }

    AHardwareBuffer *buffer = nullptr;
    if (AImage_getHardwareBuffer(next.image, &buffer) != AMEDIA_OK || !buffer) {
        LOGE(TAG, "get hardware buffer failed");
        releaseImage(next);
        return false;
    }

    const EGLint attrs[] = {EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE};
    next.eglImage = ext().createImage(eglGetCurrentDisplay(), EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID,
                                      ext().getNativeClientBuffer(buffer), attrs);
    if (next.eglImage == EGL_NO_IMAGE_KHR) {
        LOGE(TAG, "create EGL image failed, err = 0x%x", eglGetError());
        releaseImage(next);
        return false;
    }

    glBindTexture(GL_TEXTURE_EXTERNAL_OES, texture);
    ext().imageTargetTexture2D(GL_TEXTURE_EXTERNAL_OES, (GLeglImageOES) next.eglImage);
    glBindTexture(GL_TEXTURE_EXTERNAL_OES, 0);

    updateCrop(next.image, buffer);
    previous = current;
    current = next;
    return true;
}

void OES_RenderLogic::updateCrop(const AImage *image, const AHardwareBuffer *buffer) {
    crop[0] = crop[1] = 0;
    crop[2] = crop[3] = 1;

    AHardwareBuffer_Desc desc = {};
    AHardwareBuffer_describe(buffer, &desc);
    AImageCropRect rect = {};
    if (AImage_getCropRect(image, &rect) != AMEDIA_OK || desc.width == 0 || desc.height == 0) {
        return;
    }

    // 解码器的buffer会按宏块对齐，例如1080p实际是1088行，多出来的部分不能显示。
    // 被裁切的边还要向内缩半个色度像素（即1个亮度像素），否则线性插值会混入外面的颜色，出现绿边。
    auto range = [](int start, int end, int total, float &offset, float &size) {
        if (end <= start) {
            return;
        }
        const float from = start > 0 ? start + 1.0f : 0.0f;
        const float to = end < total ? end - 1.0f : (float) total;
        offset = from / total;
        size = (to - from) / total;
    };
    range(rect.left, rect.right, (int) desc.width, crop[0], crop[2]);
    range(rect.top, rect.bottom, (int) desc.height, crop[1], crop[3]);
}

void OES_RenderLogic::bindTextures() {
    renderProgram.use();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_EXTERNAL_OES, texture);
    renderProgram.setInt("tex", 0);
    renderProgram.setVec4("crop", crop);
    renderProgram.setBool("hlg_to_pq", hlgToPq);
}
