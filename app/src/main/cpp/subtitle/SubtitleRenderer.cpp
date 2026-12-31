#include "SubtitleRenderer.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>

#include "platform/Log.h"
#include "util/utils.h"

#define TAG "SubtitleRenderer"

using namespace std;

/// 文本字幕没有结束时间时的显示时长
static constexpr int64_t DEFAULT_TEXT_DURATION_US = 5000 * 1000;
/// 推算下一帧时间时，帧间隔的上限
static constexpr int64_t MAX_LOOKAHEAD_US = 100 * 1000;
/// 图集的最大边长，OpenGL ES 3设备普遍支持
static constexpr int MAX_ATLAS_SIZE = 4096;
/// 图块之间的间隔，避免线性插值时混入相邻的图块
static constexpr int ATLAS_PADDING = 1;

/// 文本字幕的样式，都是相对画面高度的比例。ASS的字号包含行距，中文字体大约是实际字高的1.45倍
static constexpr double TEXT_FONT_SIZE = 0.065;
static constexpr double TEXT_OUTLINE = 0.004;
static constexpr double TEXT_MARGIN_V = 0.06;
/// libass的颜色是RGBA，其中A表示透明程度
static constexpr uint32_t COLOR_WHITE = 0xFFFFFF00;
static constexpr uint32_t COLOR_BLACK = 0x00000000;

static void assMessageCallback(int level, const char *fmt, va_list args, void *) {
    // 0~3是错误和警告，4以上是普通信息，数量很多
    if (level <= 3) {
        __android_log_vprint(level <= 1 ? ANDROID_LOG_ERROR : ANDROID_LOG_WARN, "libass", fmt, args);
    }
}

// region atlas

struct AtlasItem {
    int width;
    int height;
    int x = 0;
    int y = 0;
};

/// 按高度从大到小逐行摆放。放不下时返回false
static bool packAtlas(vector<AtlasItem> &items, int &atlasWidth, int &atlasHeight) {
    int maxWidth = 0;
    double area = 0;
    for (const AtlasItem &item : items) {
        maxWidth = max(maxWidth, item.width + ATLAS_PADDING);
        area += (double) (item.width + ATLAS_PADDING) * (item.height + ATLAS_PADDING);
    }
    atlasWidth = min(MAX_ATLAS_SIZE, max(maxWidth, (int) ceil(sqrt(area) * 1.1)));
    if (maxWidth > atlasWidth) {
        return false;
    }

    vector<size_t> order(items.size());
    iota(order.begin(), order.end(), 0);
    sort(order.begin(), order.end(), [&](size_t a, size_t b) { return items[a].height > items[b].height; });

    int x = 0, y = 0, rowHeight = 0;
    for (size_t index : order) {
        AtlasItem &item = items[index];
        if (x + item.width + ATLAS_PADDING > atlasWidth) {
            x = 0;
            y += rowHeight;
            rowHeight = 0;
        }
        item.x = x;
        item.y = y;
        x += item.width + ATLAS_PADDING;
        rowHeight = max(rowHeight, item.height + ATLAS_PADDING);
    }
    atlasHeight = y + rowHeight;
    return atlasHeight <= MAX_ATLAS_SIZE;
}

/// 分配图集，并填好每个矩形在图集里的位置。没有内容或者放不下时返回空
static shared_ptr<SubtitleOverlay> createOverlay(vector<AtlasItem> &items, int channels, int width, int height) {
    if (items.empty()) {
        return nullptr;
    }
    auto overlay = make_shared<SubtitleOverlay>();
    if (!packAtlas(items, overlay->atlasWidth, overlay->atlasHeight)) {
        LOGW(TAG, "subtitle is too large, image count = %zu", items.size());
        return nullptr;
    }
    overlay->canvasWidth = width;
    overlay->canvasHeight = height;
    overlay->channels = channels;
    overlay->atlas.resize((size_t) overlay->atlasWidth * overlay->atlasHeight * channels);
    overlay->quads.resize(items.size());
    for (size_t i = 0; i < items.size(); i++) {
        SubtitleOverlay::Quad &quad = overlay->quads[i];
        quad.atlasX = items[i].x;
        quad.atlasY = items[i].y;
        quad.atlasWidth = items[i].width;
        quad.atlasHeight = items[i].height;
    }
    return overlay;
}

// endregion

// region control

SubtitleRenderer::~SubtitleRenderer() {
    stop();
}

void SubtitleRenderer::setFontConfig(const string &path) {
    fontConfigPath = path;
}

void SubtitleRenderer::setVideoSize(int width, int height) {
    lock_guard<std::mutex> lock(mutex);
    videoWidth = width;
    videoHeight = height;
}

void SubtitleRenderer::start(const SubtitleConfig &newConfig, const Callback &cb) {
    stop();
    config = newConfig;
    callback = cb;
    {
        lock_guard<std::mutex> lock(mutex);
        stopFlag = false;
        active = true;
    }
    renderThread = new thread(&SubtitleRenderer::renderLoop, this);
}

void SubtitleRenderer::stop() {
    if (!renderThread) {
        return;
    }
    {
        lock_guard<std::mutex> lock(mutex);
        stopFlag = true;
        active = false;
        hasRequest = false;
        current = nullptr;
    }
    cond.notify_all();
    renderThread->join();
    delete renderThread;
    renderThread = nullptr;
}

void SubtitleRenderer::flush(int serial) {
    lock_guard<std::mutex> lock(mutex);
    minSerial = serial;
    hasRequest = false;
    current = nullptr;
}

shared_ptr<const SubtitleOverlay> SubtitleRenderer::getOverlay(int64_t ptsUS, int width, int height) {
    shared_ptr<const SubtitleOverlay> result;
    {
        lock_guard<std::mutex> lock(mutex);
        if (!active) {
            return nullptr;
        }
        const int64_t interval = ptsUS - lastPtsUS;
        lastPtsUS = ptsUS;
        request.ptsUS = ptsUS + (interval > 0 && interval <= MAX_LOOKAHEAD_US ? interval : 0);
        request.width = width;
        request.height = height;
        hasRequest = true;
        result = current;
    }
    cond.notify_all();
    return result;
}

// endregion

// region render thread

void SubtitleRenderer::renderLoop() {
    LOGD(TAG, "subtitle loop start");
    const bool ready = config.type == SubtitleType::BITMAP || initAss();
    shared_ptr<const SubtitleOverlay> overlay;
    int overlaySerial = 0;

    while (ready) {
        Request req;
        int serial, storageWidth, storageHeight;
        {
            unique_lock<std::mutex> lock(mutex);
            cond.wait(lock, [this] { return stopFlag || hasRequest; });
            if (stopFlag) {
                break;
            }
            hasRequest = false;
            req = request;
            serial = minSerial;
            storageWidth = videoWidth;
            storageHeight = videoHeight;
        }

        takeFrames(serial);
        if (req.width <= 0 || req.height <= 0) {
            continue;
        }
        const bool changed = config.type == SubtitleType::BITMAP
                             ? renderBitmap(req, storageWidth, storageHeight, overlay)
                             : renderAss(req, storageWidth, storageHeight, overlay);
        if (!changed && overlaySerial == serial) {
            continue;
        }

        lock_guard<std::mutex> lock(mutex);
        // 渲染期间发生了seek或者停止，结果已经过期。下一次即使画面没有变化也要重新设置
        if (!stopFlag && minSerial == serial) {
            current = overlay;
            overlaySerial = serial;
        } else {
            overlaySerial = serial - 1;
        }
    }

    clearBitmaps();
    releaseAss();
    LOGD(TAG, "subtitle loop exit");
}

bool SubtitleRenderer::initAss() {
    const int64_t startTime = getSteadyClockMicros();
    renderedWidth = renderedHeight = 0;

    library = ass_library_init();
    if (!library) {
        LOGE(TAG, "init libass failed");
        return false;
    }
    ass_set_message_cb(library, assMessageCallback, nullptr);
    for (const SubtitleFont &font : config.fonts) {
        ass_add_font(library, font.name.c_str(), (const char *) font.data, (int) font.size);
    }

    renderer = ass_renderer_init(library);
    track = renderer ? ass_new_track(library) : nullptr;
    if (!track) {
        LOGE(TAG, "create ASS renderer failed");
        releaseAss();
        return false;
    }
    // 第一次运行时要扫描所有系统字体，之后使用缓存
    ass_set_fonts(renderer, nullptr, "sans-serif", ASS_FONTPROVIDER_FONTCONFIG,
                  fontConfigPath.empty() ? nullptr : fontConfigPath.c_str(), 1);

    if (!config.header.empty()) {
        ass_process_codec_private(track, config.header.data(), (int) config.header.size());
    }
    if (config.type == SubtitleType::TEXT) {
        applyTextStyle();
    }
    LOGI(TAG, "init libass, embedded fonts = %zu, cost %.1f ms", config.fonts.size(),
         (getSteadyClockMicros() - startTime) / 1000.0);
    return true;
}

void SubtitleRenderer::releaseAss() {
    if (track) {
        ass_free_track(track);
        track = nullptr;
    }
    if (renderer) {
        ass_renderer_done(renderer);
        renderer = nullptr;
    }
    if (library) {
        ass_library_done(library);
        library = nullptr;
    }
    knownTexts.clear();
}

void SubtitleRenderer::applyTextStyle() {
    const double height = track->PlayResY > 0 ? track->PlayResY : 288;
    for (int i = 0; i < track->n_styles; i++) {
        ASS_Style &style = track->styles[i];
        style.FontSize = height * TEXT_FONT_SIZE;
        style.Bold = 1;
        style.PrimaryColour = COLOR_WHITE;
        style.OutlineColour = COLOR_BLACK;
        style.BorderStyle = 1;
        style.Outline = height * TEXT_OUTLINE;
        style.Shadow = 0;
        style.MarginV = (int) lround(height * TEXT_MARGIN_V);
    }
}

void SubtitleRenderer::takeFrames(int serial) {
    if (bitmapSerial < serial) {
        clearBitmaps();
        bitmapSerial = serial;
    }
    while (SubtitleFrame *raw = callback.requireSubtitle(callback.userData)) {
        unique_ptr<SubtitleFrame> frame(raw);
        if (config.type != SubtitleType::BITMAP) {
            // 时间固定的文本，seek之后仍然有效。留着它们，往回跳时已经读过的字幕能马上显示
            addEvents(*frame);
            continue;
        }
        if (frame->serial < bitmapSerial) {
            continue;
        }
        if (frame->serial > bitmapSerial) {
            clearBitmaps();
            bitmapSerial = frame->serial;
        }
        unique_ptr<SubtitleFrame> &slot = bitmapFrames[frame->ptsUS];
        if (slot.get() == renderedBitmap) {
            renderedBitmap = nullptr;
        }
        slot = std::move(frame);
    }
}

void SubtitleRenderer::addEvents(const SubtitleFrame &frame) {
    const int64_t duration = frame.durationUS > 0 ? frame.durationUS : DEFAULT_TEXT_DURATION_US;
    for (const string &event : frame.events) {
        if (config.type == SubtitleType::ASS) {
            // libass根据ReadOrder去重
            ass_process_chunk(track, event.data(), (int) event.size(), frame.ptsUS / 1000, duration / 1000);
            continue;
        }
        // 文本字幕的ReadOrder是FFmpeg自己编的，seek之后会从头开始，不能用来去重，要换成我们自己的编号
        const size_t comma = event.find(',');
        if (comma == string::npos) {
            continue;
        }
        const string content = event.substr(comma);
        if (!knownTexts.insert(to_string(frame.ptsUS) + content).second) {
            continue;
        }
        const string renumbered = to_string(knownTexts.size()) + content;
        ass_process_chunk(track, renumbered.data(), (int) renumbered.size(), frame.ptsUS / 1000, duration / 1000);
    }
}

void SubtitleRenderer::clearBitmaps() {
    bitmapFrames.clear();
    renderedBitmap = nullptr;
}

bool SubtitleRenderer::renderAss(const Request &req, int storageWidth, int storageHeight,
                                 shared_ptr<const SubtitleOverlay> &overlay) {
    const bool sizeChanged = req.width != renderedWidth || req.height != renderedHeight;
    if (sizeChanged) {
        ass_set_frame_size(renderer, req.width, req.height);
        renderedWidth = req.width;
        renderedHeight = req.height;
    }
    ass_set_storage_size(renderer, storageWidth, storageHeight);

    int change = 0;
    ASS_Image *images = ass_render_frame(renderer, track, req.ptsUS / 1000, &change);
    if (change == 0 && !sizeChanged) {
        return false;
    }

    vector<const ASS_Image *> visible;
    vector<AtlasItem> items;
    for (const ASS_Image *image = images; image; image = image->next) {
        if (image->w > 0 && image->h > 0 && (image->color & 0xFF) != 0xFF) {
            visible.push_back(image);
            items.push_back({image->w, image->h});
        }
    }
    shared_ptr<SubtitleOverlay> result = createOverlay(items, 1, req.width, req.height);
    for (size_t i = 0; result && i < visible.size(); i++) {
        const ASS_Image *image = visible[i];
        SubtitleOverlay::Quad &quad = result->quads[i];
        quad.left = (float) image->dst_x;
        quad.top = (float) image->dst_y;
        quad.right = quad.left + (float) image->w;
        quad.bottom = quad.top + (float) image->h;
        quad.color[0] = image->color >> 24;
        quad.color[1] = image->color >> 16;
        quad.color[2] = image->color >> 8;
        quad.color[3] = 255 - (image->color & 0xFF);
        uint8_t *dst = result->atlas.data() + (size_t) quad.atlasY * result->atlasWidth + quad.atlasX;
        for (int row = 0; row < image->h; row++) {
            memcpy(dst + (size_t) row * result->atlasWidth, image->bitmap + (ptrdiff_t) row * image->stride, image->w);
        }
    }
    overlay = result;
    return true;
}

/// 0xAARRGGBB -> 预乘的RGBA，按字节顺序存放
static uint32_t premultiply(uint32_t argb) {
    const uint32_t a = argb >> 24;
    const uint32_t r = ((argb >> 16) & 0xFF) * a / 255;
    const uint32_t g = ((argb >> 8) & 0xFF) * a / 255;
    const uint32_t b = (argb & 0xFF) * a / 255;
    return a << 24 | b << 16 | g << 8 | r;
}

bool SubtitleRenderer::renderBitmap(const Request &req, int storageWidth, int storageHeight,
                                    shared_ptr<const SubtitleOverlay> &overlay) {
    // 最后一条已经开始的字幕，在它之前的不会再用到
    const SubtitleFrame *frame = nullptr;
    auto next = bitmapFrames.upper_bound(req.ptsUS);
    if (next != bitmapFrames.begin()) {
        auto it = prev(next);
        frame = it->second.get();
        bitmapFrames.erase(bitmapFrames.begin(), it);
        if (frame->durationUS != SubtitleFrame::UNKNOWN_DURATION && req.ptsUS >= frame->ptsUS + frame->durationUS) {
            frame = nullptr;
        }
    }
    if (frame == renderedBitmap && req.width == renderedWidth && req.height == renderedHeight) {
        // 上一条已经被清除，而画面还在
        const bool cleared = !frame && overlay;
        if (cleared) {
            overlay = nullptr;
        }
        return cleared;
    }
    renderedBitmap = frame;
    renderedWidth = req.width;
    renderedHeight = req.height;
    overlay = nullptr;
    if (!frame) {
        return true;
    }

    vector<AtlasItem> items;
    for (const SubtitleBitmap &bitmap : frame->bitmaps) {
        items.push_back({bitmap.width, bitmap.height});
    }
    shared_ptr<SubtitleOverlay> result = createOverlay(items, 4, req.width, req.height);
    if (!result) {
        return true;
    }

    // 图像字幕按完整的画布制作，而视频可能裁掉了上下黑边，所以按宽度缩放，垂直方向居中
    const int canvasWidth = frame->canvasWidth > 0 ? frame->canvasWidth : storageWidth;
    const int canvasHeight = frame->canvasHeight > 0 ? frame->canvasHeight : storageHeight;
    const float scale = canvasWidth > 0 ? (float) req.width / (float) canvasWidth : 1;
    const float offsetY = ((float) req.height - (float) canvasHeight * scale) / 2;
    for (size_t i = 0; i < frame->bitmaps.size(); i++) {
        const SubtitleBitmap &bitmap = frame->bitmaps[i];
        SubtitleOverlay::Quad &quad = result->quads[i];
        quad.left = (float) bitmap.x * scale;
        quad.top = (float) bitmap.y * scale + offsetY;
        quad.right = quad.left + (float) bitmap.width * scale;
        quad.bottom = quad.top + (float) bitmap.height * scale;
        memset(quad.color, 255, sizeof(quad.color));

        uint32_t palette[256];
        transform(bitmap.palette.begin(), bitmap.palette.end(), palette, premultiply);
        for (int row = 0; row < bitmap.height; row++) {
            const uint8_t *src = bitmap.indices.data() + (size_t) row * bitmap.width;
            uint8_t *dst = result->atlas.data() +
                           ((size_t) (quad.atlasY + row) * result->atlasWidth + quad.atlasX) * 4;
            for (int col = 0; col < bitmap.width; col++) {
                memcpy(dst + (size_t) col * 4, &palette[src[col]], 4);
            }
        }
    }
    overlay = result;
    return true;
}

// endregion
