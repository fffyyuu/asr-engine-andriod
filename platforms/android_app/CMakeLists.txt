# platforms/android_app/CMakeLists.txt
# Android 项目根 CMakeLists.txt
# 实际编译由 app/build.gradle 中的 externalNativeBuild 触发

# 此文件作为 Android 项目的 CMake 入口，链接 core 层和 JNI 层
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Android 特定：查找 sherpa-onnx Android 静态库
set(SHERPA_ONNX_ANDROID_ROOT "${CMAKE_SOURCE_DIR}/../../../third_party/sherpa-onnx/android-arm64-v8a")

find_path(SHERPA_ONNX_INCLUDE_DIR
    NAMES c-api.h
    PATHS ${SHERPA_ONNX_ANDROID_ROOT}
    PATH_SUFFIXES include sherpa-onnx/c-api
    NO_DEFAULT_PATH
)

find_library(SHERPA_ONNX_LIBRARY
    NAMES sherpa-onnx-c-api sherpa-onnx
    PATHS ${SHERPA_ONNX_ANDROID_ROOT}
    PATH_SUFFIXES lib
    NO_DEFAULT_PATH
)

# 核心层源码（Android 上直接编译，不链接静态库）
set(ASR_CORE_SOURCES
    ../../../core/src/engine.cpp
    ../../../core/src/model_manager.cpp
    ../../../core/src/wav_reader.cpp
)

# JNI 层
set(ANDROID_JNI_SOURCES
    app/src/main/cpp/native-lib.cpp
)

add_library(asr_engine SHARED ${ASR_CORE_SOURCES} ${ANDROID_JNI_SOURCES})

target_include_directories(asr_engine
    PUBLIC
        ../../../core/include
    PRIVATE
        ${SHERPA_ONNX_INCLUDE_DIR}
)

if(SHERPA_ONNX_LIBRARY)
    target_link_libraries(asr_engine
        ${SHERPA_ONNX_LIBRARY}
        android
        log
    )
else()
    target_link_libraries(asr_engine
        android
        log
    )
endif()

# 如果找不到库，发出警告但不中断
if(NOT SHERPA_ONNX_INCLUDE_DIR)
    message(WARNING "sherpa-onnx Android header not found. Expected at: ${SHERPA_ONNX_ANDROID_ROOT}")
endif()
if(NOT SHERPA_ONNX_LIBRARY)
    message(WARNING "sherpa-onnx Android library not found. Expected at: ${SHERPA_ONNX_ANDROID_ROOT}")
endif()
