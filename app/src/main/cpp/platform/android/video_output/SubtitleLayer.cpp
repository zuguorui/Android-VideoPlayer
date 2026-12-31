#include "SubtitleLayer.h"

#include <cstddef>
#include <cstring>
#include <vector>

#include "ShaderScripts.h"
#include "platform/Log.h"

#define TAG "SubtitleLayer"

using namespace std;

SubtitleLayer::SubtitleLayer(AVColorTransferCharacteristic outputTrc) {
    outputMode = outputTrc == AVCOL_TRC_SMPTE2084 ? 1 : outputTrc == AVCOL_TRC_ARIB_STD_B67 ? 2 : 0;
    if (!renderProgram.compile(subtitle_vert_code, subtitle_frag_code)) {
        LOGE(TAG, "compile program failed");
        return;
    }
    glGenVertexArrays(1, &VAO);
    glGenBuffers(1, &VBO);
    glBindVertexArray(VAO);
    glBindBuffer(GL_ARRAY_BUFFER, VBO);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *) offsetof(Vertex, x));
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *) offsetof(Vertex, u));
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Vertex), (void *) offsetof(Vertex, color));
    for (GLuint i = 0; i < 3; i++) {
        glEnableVertexAttribArray(i);
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

SubtitleLayer::~SubtitleLayer() {
    glDeleteVertexArrays(1, &VAO);
    glDeleteBuffers(1, &VBO);
}

void SubtitleLayer::draw(const shared_ptr<const SubtitleOverlay> &overlay, int left, int top, int width, int height,
                         int screenWidth, int screenHeight) {
    if (!overlay || overlay->quads.empty() || !VAO) {
        uploaded.reset();
        return;
    }
    PlaneTexture &texture = overlay->channels == 1 ? alphaTexture : rgbaTexture;
    if (overlay != uploaded) {
        if (!texture.upload(overlay->atlas.data(), overlay->atlasWidth * overlay->channels, overlay->atlasWidth,
                            overlay->atlasHeight)) {
            return;
        }
        uploaded = overlay;
    }

    // 显示区域刚变化时，字幕还是按旧的大小排版的，先缩放着用
    const float scaleX = (float) width / (float) overlay->canvasWidth;
    const float scaleY = (float) height / (float) overlay->canvasHeight;
    vector<Vertex> vertices;
    vertices.reserve(overlay->quads.size() * 6);
    for (const SubtitleOverlay::Quad &quad : overlay->quads) {
        const float x0 = ((float) left + quad.left * scaleX) / (float) screenWidth * 2 - 1;
        const float x1 = ((float) left + quad.right * scaleX) / (float) screenWidth * 2 - 1;
        const float y0 = 1 - ((float) top + quad.top * scaleY) / (float) screenHeight * 2;
        const float y1 = 1 - ((float) top + quad.bottom * scaleY) / (float) screenHeight * 2;
        const float u0 = (float) quad.atlasX / (float) overlay->atlasWidth;
        const float u1 = (float) (quad.atlasX + quad.atlasWidth) / (float) overlay->atlasWidth;
        const float v0 = (float) quad.atlasY / (float) overlay->atlasHeight;
        const float v1 = (float) (quad.atlasY + quad.atlasHeight) / (float) overlay->atlasHeight;
        Vertex corners[4] = {{x0, y0, u0, v0}, {x1, y0, u1, v0}, {x1, y1, u1, v1}, {x0, y1, u0, v1}};
        for (Vertex &vertex : corners) {
            memcpy(vertex.color, quad.color, sizeof(vertex.color));
        }
        for (int index : {0, 1, 2, 0, 2, 3}) {
            vertices.push_back(corners[index]);
        }
    }

    renderProgram.use();
    texture.bind(0);
    renderProgram.setInt("tex", 0);
    renderProgram.setBool("alpha_only", overlay->channels == 1);
    renderProgram.setInt("output_mode", outputMode);

    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glBindVertexArray(VAO);
    glBindBuffer(GL_ARRAY_BUFFER, VBO);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr) (vertices.size() * sizeof(Vertex)), vertices.data(), GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, (GLsizei) vertices.size());
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    glDisable(GL_BLEND);
}
