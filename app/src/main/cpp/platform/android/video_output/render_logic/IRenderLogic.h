//
// Created by zu on 2024/8/6.
//

#pragma once

#include <GLES3/gl3.h>

#include "defines/ScaleType.h"
#include "model/FrameWrapper.h"
#include "platform/android/video_output/gl_data.h"
#include "platform/android/video_output/gl_utils.h"

/// 某一种像素格式的渲染逻辑。所有方法都必须在GL线程调用。
class IRenderLogic {
public:
    IRenderLogic() = default;
    IRenderLogic(const IRenderLogic &) = delete;
    IRenderLogic &operator=(const IRenderLogic &) = delete;

    virtual ~IRenderLogic() {
        deleteVertex();
    }

    virtual const char *name() = 0;

    virtual bool isReady() = 0;

    /// 把一帧图像更新到纹理。失败时保留上一帧的内容
    virtual bool update(const FrameWrapper *frame) = 0;

    /// 绘制当前的纹理
    void draw() {
        if (vertexDirty) {
            updateVertex();
            vertexDirty = false;
        }
        glViewport(0, 0, screenWidth, screenHeight);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        if (!VAO) {
            return;
        }
        bindTextures();
        glBindVertexArray(VAO);
        glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, nullptr);
        glBindVertexArray(0);
    }

    void setFrameSize(int width, int height) {
        setValue(frameWidth, width);
        setValue(frameHeight, height);
    }

    void setScreenSize(int width, int height) {
        setValue(screenWidth, width);
        setValue(screenHeight, height);
    }

    void setScaleType(ScaleType type) {
        setValue(scaleType, type);
    }

    void setRotation(int degree) {
        setValue(rotation, degree);
    }

protected:
    /// 激活着色器程序，绑定纹理和参数
    virtual void bindTextures() = 0;

private:
    int frameWidth = 0;
    int frameHeight = 0;
    int screenWidth = 0;
    int screenHeight = 0;
    ScaleType scaleType = ScaleType::FIT;
    int rotation = 0;
    bool vertexDirty = true;

    GLuint VAO = 0, VBO = 0, EBO = 0;

    template<typename T>
    void setValue(T &field, T value) {
        if (field != value) {
            field = value;
            vertexDirty = true;
        }
    }

    void updateVertex() {
        deleteVertex();
        float vertexData[20];
        if (compute_vertex(screenWidth, screenHeight, frameWidth, frameHeight, rotation, scaleType, vertexData)) {
            create_vertex_objects(VAO, VBO, EBO, vertexData, EBO_indices);
        }
    }

    void deleteVertex() {
        glDeleteVertexArrays(1, &VAO);
        glDeleteBuffers(1, &VBO);
        glDeleteBuffers(1, &EBO);
        VAO = VBO = EBO = 0;
    }
};
