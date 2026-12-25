#include "asr_core/model_manager.h"

#include <cstdlib>
#include <fstream>
#include <iostream>

#ifdef __ANDROID__
#include <sys/stat.h>
#else
#include <filesystem>
#endif

namespace asr {

ModelInfo ModelManager::GetDefaultModelInfo() {
    ModelInfo info;
    info.name = "Zipformer-14M-zh";
    info.version = "2023-02-23";
    info.url = "https://github.com/k2-fsa/sherpa-onnx/releases/download/asr-models/sherpa-onnx-streaming-zipformer-zh-14M-2023-02-23.tar.bz2";
    info.archive_name = "sherpa-onnx-streaming-zipformer-zh-14M-2023-02-23.tar.bz2";
    info.model_dir_name = "sherpa-onnx-streaming-zipformer-zh-14M-2023-02-23";
    info.expected_size = 62914560;  // 约 60MB
    return info;
}

#ifdef __ANDROID__
static bool file_exists(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}
static size_t file_size(const std::string& path) {
    struct stat st;
    if (stat(path.c_str(), &st) == 0) return st.st_size;
    return 0;
}
#else
static bool file_exists(const std::string& path) {
    return std::filesystem::exists(path);
}
static size_t file_size(const std::string& path) {
    return std::filesystem::file_size(path);
}
#endif

bool ModelManager::IsModelReady(const std::string& model_dir) {
    if (!file_exists(model_dir)) {
        return false;
    }
    return ValidateModelStructure(model_dir);
}

bool ModelManager::ValidateModelStructure(const std::string& model_dir) {
    // Zipformer Transducer 需要三个 ONNX 文件 + tokens
    // 支持 fp32 和 int8 两种版本，优先检查 fp32
    const std::string encoder_fp32 = model_dir + "/encoder-epoch-99-avg-1.onnx";
    const std::string decoder_fp32 = model_dir + "/decoder-epoch-99-avg-1.onnx";
    const std::string joiner_fp32  = model_dir + "/joiner-epoch-99-avg-1.onnx";
    const std::string encoder_int8 = model_dir + "/encoder-epoch-99-avg-1.int8.onnx";
    const std::string decoder_int8 = model_dir + "/decoder-epoch-99-avg-1.int8.onnx";
    const std::string joiner_int8  = model_dir + "/joiner-epoch-99-avg-1.int8.onnx";
    const std::string tokens_file  = model_dir + "/tokens.txt";

    bool has_fp32 = file_exists(encoder_fp32) && file_exists(decoder_fp32) && file_exists(joiner_fp32);
    bool has_int8 = file_exists(encoder_int8) && file_exists(decoder_int8) && file_exists(joiner_int8);

    if (!has_fp32 && !has_int8) {
        std::cerr << "[ModelManager] 缺少模型 ONNX 文件（需要 fp32 或 int8 版本的 encoder/decoder/joiner）" << std::endl;
        return false;
    }
    if (!file_exists(tokens_file)) {
        std::cerr << "[ModelManager] 缺少词表文件: " << tokens_file << std::endl;
        return false;
    }

    // 粗略检查 encoder 大小（fp32 应大于 30MB，int8 应大于 15MB）
    auto enc_size = has_fp32 ? file_size(encoder_fp32) : file_size(encoder_int8);
    if (enc_size < 15 * 1024 * 1024) {
        std::cerr << "[ModelManager] encoder 文件异常过小: " << enc_size << " bytes" << std::endl;
        return false;
    }

    return true;
}

std::string ModelManager::GetDefaultModelDir() {
#ifdef _WIN32
    const char* local_app_data = std::getenv("LOCALAPPDATA");
    if (local_app_data) {
        return std::string(local_app_data) + "/ASRApp/models/sherpa-onnx-streaming-zipformer-zh-14M-2023-02-23";
    }
    // fallback
    return "./models/sherpa-onnx-streaming-zipformer-zh-14M-2023-02-23";
#else
    const char* home = std::getenv("HOME");
    if (home) {
        return std::string(home) + "/.local/share/asrapp/models/sherpa-onnx-streaming-zipformer-zh-14M-2023-02-23";
    }
    return "./models/sherpa-onnx-streaming-zipformer-zh-14M-2023-02-23";
#endif
}

} // namespace asr
