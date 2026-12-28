#pragma once

#include <string>

enum class FileType {
    LOCAL_FILE,
    RTSP,
    RTMP,
};

struct FileDesc {
    FileType type = FileType::LOCAL_FILE;
    std::string path;
};
