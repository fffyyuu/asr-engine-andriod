# platforms/ios_app/CMakeLists.txt
# iOS App 构建配置
# 使用 CMake 生成 Xcode 项目

if(NOT IOS)
    message(FATAL_ERROR "This directory is only for iOS builds. Set CMAKE_SYSTEM_NAME=iOS.")
endif()

set(CMAKE_OSX_DEPLOYMENT_TARGET "14.0")
set(CMAKE_XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "" CACHE STRING "Apple Development Team ID")

# 查找 sherpa-onnx iOS 静态库
set(SHERPA_ONNX_IOS_ROOT "${CMAKE_SOURCE_DIR}/third_party/sherpa-onnx/ios-arm64")

find_path(SHERPA_ONNX_INCLUDE_DIR
    NAMES c-api.h
    PATHS ${SHERPA_ONNX_IOS_ROOT}
    PATH_SUFFIXES include
    NO_DEFAULT_PATH
)

find_library(SHERPA_ONNX_LIBRARY
    NAMES sherpa-onnx-c-api sherpa-onnx
    PATHS ${SHERPA_ONNX_IOS_ROOT}
    PATH_SUFFIXES lib
    NO_DEFAULT_PATH
)

# 核心层源码
set(ASR_CORE_SOURCES
    ../../core/src/engine.cpp
    ../../core/src/model_manager.cpp
    ../../core/src/wav_reader.cpp
)

# iOS 源文件
set(IOS_SOURCES
    ASRApp/App.swift
    ASRApp/ContentView.swift
    ASRApp/ASRViewModel.swift
    ASRApp/ASRBridge.mm
)

set(IOS_HEADERS
    ASRApp/ASRBridge.h
)

add_executable(ASRApp MACOSX_BUNDLE
    ${ASR_CORE_SOURCES}
    ${IOS_SOURCES}
    ${IOS_HEADERS}
)

target_include_directories(ASRApp
    PUBLIC
        ../../core/include
    PRIVATE
        ${SHERPA_ONNX_INCLUDE_DIR}
)

set_target_properties(ASRApp PROPERTIES
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/ASRApp/Info.plist
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "com.asr.engine"
    XCODE_ATTRIBUTE_SWIFT_VERSION "5.9"
    XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC YES
    XCODE_ATTRIBUTE_OBJC_BRIDGE_HEADER "ASRApp/ASRBridge.h"
)

if(SHERPA_ONNX_LIBRARY)
    target_link_libraries(ASRApp
        ${SHERPA_ONNX_LIBRARY}
        "-framework Foundation"
        "-framework AVFoundation"
        "-framework SwiftUI"
    )
else()
    target_link_libraries(ASRApp
        "-framework Foundation"
        "-framework AVFoundation"
        "-framework SwiftUI"
    )
endif()

if(NOT SHERPA_ONNX_INCLUDE_DIR)
    message(WARNING "sherpa-onnx iOS header not found at: ${SHERPA_ONNX_IOS_ROOT}")
endif()
if(NOT SHERPA_ONNX_LIBRARY)
    message(WARNING "sherpa-onnx iOS library not found at: ${SHERPA_ONNX_IOS_ROOT}")
endif()
