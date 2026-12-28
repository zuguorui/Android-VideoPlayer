//
// Created by 祖国瑞 on 2023/1/8.
//

#pragma once

extern "C" {
#include "FFmpeg/libavcodec/packet.h"
}

/// 持有一个AVPacket。packet为空并带有FLAG_EOS时表示流结束。
struct PacketWrapper {
    AVPacket *packet = nullptr;
    int flags = 0;

    explicit PacketWrapper(AVPacket *packet, int flags = 0) : packet(packet), flags(flags) {}
    PacketWrapper(const PacketWrapper &) = delete;
    PacketWrapper &operator=(const PacketWrapper &) = delete;

    ~PacketWrapper() {
        av_packet_free(&packet);
    }
};
