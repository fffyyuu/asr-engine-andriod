# app/CMakeLists.txt - Android App native build entry
cmake_minimum_required(VERSION 3.22)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# sherpa-onnx 头文件（复用 windows-x64 的，C API 头文件平台无关）
set(SHERPA_ONNX_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../third_party/sherpa-onnx/windows-x64/include")

# Android 动态库路径
set(SHERPA_ONNX_ANDROID_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../third_party/sherpa-onnx/android-arm64-v8a/jniLibs/arm64-v8a")

# 直接指定 .so 路径（避免 find_library 的不确定性）
set(SHERPA_ONNX_LIBRARY "${SHERPA_ONNX_ANDROID_ROOT}/libsherpa-onnx-c-api.so")
set(ONNXRUNTIME_LIBRARY "${SHERPA_ONNX_ANDROID_ROOT}/libonnxruntime.so")

# 检查库文件是否存在
if(NOT EXISTS ${SHERPA_ONNX_LIBRARY})
    message(FATAL_ERROR "sherpa-onnx library not found: ${SHERPA_ONNX_LIBRARY}")
endif()
if(NOT EXISTS ${ONNXRUNTIME_LIBRARY})
    message(FATAL_ERROR "onnxruntime library not found: ${ONNXRUNTIME_LIBRARY}")
endif()

# ===== ASR 引擎 =====
set(ASR_CORE_SOURCES
    ../../../core/src/engine.cpp
    ../../../core/src/model_manager.cpp
    ../../../core/src/wav_reader.cpp
)

set(ANDROID_JNI_SOURCES
    src/main/cpp/native-lib.cpp
)

add_library(asr_engine SHARED ${ASR_CORE_SOURCES} ${ANDROID_JNI_SOURCES})

target_include_directories(asr_engine
    PUBLIC
        ../../../core/include
    PRIVATE
        ${SHERPA_ONNX_INCLUDE_DIR}
)

target_link_libraries(asr_engine
    ${SHERPA_ONNX_LIBRARY}
    ${ONNXRUNTIME_LIBRARY}
    android
    log
)

# ===== OPUS-MT 翻译引擎（zh-en，与 ASR 共用同一个 libonnxruntime.so 1.17.1）=====
# ORT 1.17.1 头文件（由 workflow 下载到 third_party/onnxruntime-1.17.1/include）
set(ORT_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../third_party/onnxruntime-1.17.1/include")
if(NOT EXISTS "${ORT_INCLUDE_DIR}/onnxruntime_cxx_api.h")
    message(FATAL_ERROR "onnxruntime 1.17.1 headers not found: ${ORT_INCLUDE_DIR}")
endif()

set(MT_SOURCES
    src/main/cpp/opus_mt.cpp
    src/main/cpp/mt-lib.cpp
)

add_library(mt_engine SHARED ${MT_SOURCES})

target_include_directories(mt_engine
    PRIVATE
        src/main/cpp
        ${ORT_INCLUDE_DIR}
)

target_link_libraries(mt_engine
    ${ONNXRUNTIME_LIBRARY}
    android
    log
)