#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace asr {

class Engine {
public:
    struct Config {
        std::string model_dir;        // 模型目录路径
        std::string language = "zh";  // 语言代码
        bool use_itn = true;          // 反向文本归一化
        int sample_rate = 16000;      // 音频采样率
        int num_threads = 4;          // 推理线程数
    };

    struct Result {
        std::string text;             // 识别文本
        bool is_final = false;        // 是否为句子结束
    };

    explicit Engine(const Config& config);
    ~Engine();

    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;
    Engine(Engine&&) noexcept;
    Engine& operator=(Engine&&) noexcept;

    // 流式送入音频数据（16bit PCM, mono）
    void AcceptWaveform(const int16_t* samples, size_t count);

    // 检查是否到达句子端点
    bool IsEndpoint() const;

    // 获取当前识别结果（中间结果或最终结果）
    Result GetResult() const;

    // 强制结束当前句子，返回结果并重置流
    Result FinalizeStream();

    // 标记输入结束
    void InputFinished();

    // 检查引擎是否成功初始化
    bool IsReady() const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace asr
