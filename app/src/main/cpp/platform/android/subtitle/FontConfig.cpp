#include "FontConfig.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>

#include "platform/Log.h"

#define TAG "FontConfig"

using namespace std;

/// 同一个汉字在各语言里的写法不同，优先使用简体中文的字形
static const char *CONFIG_HEAD = R"(<?xml version="1.0"?>
<!DOCTYPE fontconfig SYSTEM "fonts.dtd">
<fontconfig>
    <dir>/system/fonts</dir>
    <alias binding="same">
        <family>sans-serif</family>
        <prefer>
            <family>Noto Sans CJK SC</family>
            <family>Roboto</family>
        </prefer>
    </alias>
    <cachedir>)";
static const char *CONFIG_TAIL = R"(</cachedir>
</fontconfig>
)";

string prepareFontConfig(const string &cacheDir) {
    const string dir = cacheDir + "/fontconfig";
    if (mkdir(dir.c_str(), 0700) != 0 && errno != EEXIST) {
        LOGE(TAG, "create %s failed, err = %s", dir.c_str(), strerror(errno));
        return "";
    }
    const string path = dir + "/fonts.conf";
    const string content = CONFIG_HEAD + dir + CONFIG_TAIL;

    // 先写临时文件再改名，其他播放器可能正在读
    const string tmpPath = path + ".tmp";
    FILE *file = fopen(tmpPath.c_str(), "w");
    if (!file) {
        LOGE(TAG, "open %s failed, err = %s", tmpPath.c_str(), strerror(errno));
        return "";
    }
    const bool written = fwrite(content.data(), 1, content.size(), file) == content.size();
    if (fclose(file) != 0 || !written || rename(tmpPath.c_str(), path.c_str()) != 0) {
        LOGE(TAG, "write %s failed, err = %s", path.c_str(), strerror(errno));
        return "";
    }
    return path;
}
