#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace asr {

// 模型元数据
typedef struct ModelInfo {
    std::string name;              // 模型名称
    std::string version;           // 版本号
    std::string url;               // 下载地址
    std::string archive_name;      // 压缩包文件名
    std::string model_dir_name;    // 解压后的目录名
    int64_t expected_size = 0;     // 期望的目录总大小（字节，用于粗略校验）
} ModelInfo;

class ModelManager {
public:
    // 获取默认模型信息（Zipformer 14M 中文流式模型）
    static ModelInfo GetDefaultModelInfo();

    // 检查模型是否已就绪（目录存在且包含必要文件）
    static bool IsModelReady(const std::string& model_dir);

    // 获取模型本地存储路径
    // Windows: %LOCALAPPDATA%/ASRApp/models/
    // 其他平台由调用方传入或通过环境变量配置
    static std::string GetDefaultModelDir();

    // 验证模型目录结构（检查关键文件是否存在）
    static bool ValidateModelStructure(const std::string& model_dir);
};

} // namespace asr
