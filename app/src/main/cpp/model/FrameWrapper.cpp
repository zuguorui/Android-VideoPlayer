#include "FrameWrapper.h"

#include "defines/Constant.h"
#include "util/av_utils.h"

extern "C" {
#include "FFmpeg/libavutil/mathematics.h"
}

FrameWrapper::FrameWrapper(AVFrame *frame, int flags) : _frame(frame), _flags(flags) {
    if (frame) {
        _pts = av_rescale_q(frame->pts, frame->time_base, TIME_BASE_MICRO_SECOND);
    }
}

FrameWrapper::~FrameWrapper() {
    av_frame_free(&_frame);
}

bool FrameWrapper::isEOS() const {
    return (_flags & FLAG_EOS) != 0;
}

uint8_t *const *FrameWrapper::data() const {
    // 声道数超过AV_NUM_DATA_POINTERS的planar音频只有extended_data是完整的，其它情况它等于data
    return _frame ? _frame->extended_data : nullptr;
}

const int *FrameWrapper::linesize() const {
    return _frame ? _frame->linesize : nullptr;
}

int FrameWrapper::format() const {
    return _frame ? _frame->format : -1;
}

int FrameWrapper::width() const {
    return _frame ? _frame->width : 0;
}

int FrameWrapper::height() const {
    return _frame ? _frame->height : 0;
}

int FrameWrapper::sampleCount() const {
    return _frame ? _frame->nb_samples : 0;
}

int FrameWrapper::sampleRate() const {
    return _frame ? _frame->sample_rate : 0;
}

int FrameWrapper::channels() const {
    return _frame ? _frame->ch_layout.nb_channels : 0;
}
