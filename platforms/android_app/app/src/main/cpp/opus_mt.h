#pragma once

#include <cstddef>
#include <memory>
#include <string>

namespace opusmt {

// 资源读取抽象：Android 端用 AAssetManager 从 APK assets 读
class AssetReader {
public:
    virtual ~AssetReader() {}
    // 把 assetPath 指向的整个文件读入 out；失败返回 false
    virtual bool readWhole(const std::string& assetPath, std::string& out) = 0;
};

// OPUS-MT 单方向（zh-en）译者：加载一次，多次翻译
class OpusMt {
public:
    OpusMt();
    ~OpusMt();

    // dir 形如 "opus_models/zh-en"；实际读取名为 dir + "/" + 文件名
    bool Load(AssetReader* reader, const std::string& dir);

    // 翻译一句（UTF-8）；失败返回空串
    std::string Translate(const std::string& text, int max_len = 128);

    bool IsReady() const;

    // 运行时实际生效的 ONNX Runtime 版本（验收用，应为 1.17.1）
    static std::string Version();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace opusmt