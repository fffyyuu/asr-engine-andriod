# core/CMakeLists.txt

set(ASR_CORE_SOURCES
    src/engine.cpp
    src/model_manager.cpp
    src/wav_reader.cpp
)

set(ASR_CORE_HEADERS
    include/asr_core/engine.h
    include/asr_core/model_manager.h
    include/asr_core/audio_buffer.h
)

# 查找 sherpa-onnx
set(SHERPA_ONNX_SEARCH_PATHS
    ${CMAKE_SOURCE_DIR}/third_party/sherpa-onnx/${ASR_PLATFORM}-${ASR_ARCH}
    ${SHERPA_ONNX_ROOT}
    $ENV{SHERPA_ONNX_ROOT}
)

# 查找头文件
find_path(SHERPA_ONNX_INCLUDE_DIR
    NAMES c-api.h
    PATHS ${SHERPA_ONNX_SEARCH_PATHS}
    PATH_SUFFIXES include sherpa-onnx/c-api c-api
    DOC "sherpa-onnx C API header directory"
)

# 查找库文件（Windows: .lib, Linux: .so, macOS: .dylib, iOS/Android: .a）
if(WIN32)
    find_library(SHERPA_ONNX_LIBRARY
        NAMES sherpa-onnx-c-api sherpa-onnx-cxx-api sherpa-onnx
        PATHS ${SHERPA_ONNX_SEARCH_PATHS}
        PATH_SUFFIXES lib
        DOC "sherpa-onnx library"
    )
elseif(IOS OR ANDROID)
    find_library(SHERPA_ONNX_LIBRARY
        NAMES sherpa-onnx-c-api sherpa-onnx-cxx-api sherpa-onnx
        PATHS ${SHERPA_ONNX_SEARCH_PATHS}
        PATH_SUFFIXES lib
        DOC "sherpa-onnx static library"
    )
else()
    find_library(SHERPA_ONNX_LIBRARY
        NAMES sherpa-onnx-c-api sherpa-onnx-cxx-api sherpa-onnx
        PATHS ${SHERPA_ONNX_SEARCH_PATHS}
        PATH_SUFFIXES lib
        DOC "sherpa-onnx library"
    )
endif()

if(NOT SHERPA_ONNX_INCLUDE_DIR)
    message(WARNING "sherpa-onnx header not found. Searched: ${SHERPA_ONNX_SEARCH_PATHS}")
    message(WARNING "Please run: python scripts/download_deps.py")
    message(WARNING "Or set SHERPA_ONNX_ROOT to the extracted prebuilt library path.")
endif()

if(NOT SHERPA_ONNX_LIBRARY)
    message(WARNING "sherpa-onnx library not found. Searched: ${SHERPA_ONNX_SEARCH_PATHS}")
endif()

message(STATUS "sherpa-onnx include: ${SHERPA_ONNX_INCLUDE_DIR}")
message(STATUS "sherpa-onnx library: ${SHERPA_ONNX_LIBRARY}")

# 创建核心静态库
add_library(asr_core STATIC ${ASR_CORE_SOURCES} ${ASR_CORE_HEADERS})

target_include_directories(asr_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

if(SHERPA_ONNX_INCLUDE_DIR AND NOT SHERPA_ONNX_INCLUDE_DIR STREQUAL "SHERPA_ONNX_INCLUDE_DIR-NOTFOUND")
    target_include_directories(asr_core PRIVATE ${SHERPA_ONNX_INCLUDE_DIR})
endif()

if(SHERPA_ONNX_LIBRARY)
    target_link_libraries(asr_core
        PUBLIC
            ${SHERPA_ONNX_LIBRARY}
    )
endif()

# 平台特定链接库
if(WIN32)
    target_link_libraries(asr_core PUBLIC ws2_32 winmm)
elseif(UNIX AND NOT APPLE)
    target_link_libraries(asr_core PUBLIC pthread dl)
endif()

# Windows DLL 复制（如果有）
if(WIN32 AND SHERPA_ONNX_LIBRARY)
    get_filename_component(SHERPA_ONNX_LIB_DIR ${SHERPA_ONNX_LIBRARY} DIRECTORY)
    file(GLOB SHERPA_DLLS "${SHERPA_ONNX_LIB_DIR}/../bin/*.dll" "${SHERPA_ONNX_LIB_DIR}/*.dll")
    if(SHERPA_DLLS)
        message(STATUS "Found sherpa-onnx DLLs: ${SHERPA_DLLS}")
    endif()
endif()
