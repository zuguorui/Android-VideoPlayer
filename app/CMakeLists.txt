# For more information about using CMake with Android Studio, read the
# documentation: https://d.android.com/studio/projects/add-native-code.html

# Sets the minimum version of CMake required to build the native library.

cmake_minimum_required(VERSION 3.4.1)

add_definitions(-DOS_ANDROID)

if(ENABLE_PERFORMANCE_MONITOR STREQUAL TRUE)
        add_definitions(-DENABLE_PERFORMANCE_MONITOR)
endif ()

# Creates and names a library, sets it as either STATIC
# or SHARED, and provides the relative paths to its source code.
# You can define multiple libraries, and CMake builds them for you.
# Gradle automatically packages shared libraries with your APK.

file(GLOB CPP_FILES
        "src/main/cpp/*.cpp",
        "src/main/cpp/base/*.cpp",
        "src/main/cpp/defines/*.cpp",
        "src/main/cpp/interface/*.cpp",
        "src/main/cpp/model/*.cpp",
        "src/main/cpp/platform/*.cpp",
        "src/main/cpp/platform/android/*.cpp",
        "src/main/cpp/platform/android/audio_output/*.cpp",
        "src/main/cpp/platform/android/subtitle/*.cpp",
        "src/main/cpp/platform/android/video_output/*.cpp",
        "src/main/cpp/platform/android/video_output/render_logic/*.cpp",
        "src/main/cpp/subtitle/*.cpp",
        "src/main/cpp/util/*.cpp",
        "src/main/cpp/librtmp/*.c"
        "src/main/cpp/h264_analyze/*.cpp"
        )


include_directories("src/main/cpp/")
include_directories("src/main/cpp/base/")
include_directories("src/main/cpp/defines/")
include_directories("src/main/cpp/interface/")
include_directories("src/main/cpp/model/")
include_directories("src/main/cpp/platform/")
include_directories("src/main/cpp/platform/android/")
include_directories("src/main/cpp/platform/android/audio_output/")
include_directories("src/main/cpp/platform/android/video_output/")
include_directories("src/main/cpp/platform/android/video_output/render_logic/")
include_directories("src/main/cpp/FFmpeg/")
include_directories("src/main/cpp/librtmp/")
include_directories("src/main/cpp/openssl/")
include_directories("src/main/cpp/h264_analyze/")



add_library( # Sets the name of the library.
        native-lib

        # Sets the library as a shared library.
        SHARED

        # Provides a relative path to your source file(s).
        ${CPP_FILES})

# Searches for a specified prebuilt library and stores the path as a
# variable. Because CMake includes system libraries in the search path by
# default, you only need to specify the name of the public NDK library
# you want to add. CMake verifies that the library exists before
# completing its build.

find_library( # Sets the name of the path variable.
        log-lib

        # Specifies the name of the NDK library that
        # you want CMake to locate.
        log)

find_library(
        media-lib
        mediandk
)

find_package (oboe REQUIRED CONFIG)


# Specifies libraries CMake should link to your target library. You
# can link multiple libraries, such as libraries you define in this
# build script, prebuilt third-party libraries, or system libraries.

target_link_libraries( # Specifies the target library.
        native-lib
        android
        # Links the target library to the log library
        # included in the NDK.
        ${log-lib}
        ${media-lib}
        OpenSLES
        GLESv3
        EGL
        z
        oboe::oboe
        ${CMAKE_SOURCE_DIR}/jniLibs/${ANDROID_ABI}/libavformat.so
        ${CMAKE_SOURCE_DIR}/jniLibs/${ANDROID_ABI}/libavfilter.so
        ${CMAKE_SOURCE_DIR}/jniLibs/${ANDROID_ABI}/libavcodec.so
        ${CMAKE_SOURCE_DIR}/jniLibs/${ANDROID_ABI}/libavutil.so
        ${CMAKE_SOURCE_DIR}/jniLibs/${ANDROID_ABI}/libswresample.so
        ${CMAKE_SOURCE_DIR}/jniLibs/${ANDROID_ABI}/libswscale.so
        ${CMAKE_SOURCE_DIR}/jniLibs/${ANDROID_ABI}/libass.so
        ${CMAKE_SOURCE_DIR}/jniLibs/${ANDROID_ABI}/libcrypto.so
        ${CMAKE_SOURCE_DIR}/jniLibs/${ANDROID_ABI}/libssl.so
        )
