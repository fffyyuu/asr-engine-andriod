#include "asr_core/engine.h"

#include <algorithm>
#include <cstring>
#include <iostream>
#include <vector>

// sherpa-onnx C API 头文件
// 实际路径取决于预编译库的放置位置，CMake 中会通过 target_include_directories 配置
#include "sherpa-onnx/c-api/c-api.h"

namespace asr {

// Pimpl 实现
class Engine::Impl {
public:
    const SherpaOnnxOnlineRecognizer* recognizer = nullptr;
    const SherpaOnnxOnlineStream* stream = nullptr;
    bool ready = false;

    Impl() = default;

    ~Impl() {
        ResetStream();
        if (recognizer) {
            SherpaOnnxDestroyOnlineRecognizer(recognizer);
        }
    }

    void ResetStream() {
        if (stream) {
            SherpaOnnxDestroyOnlineStream(stream);
            stream = nullptr;
        }
    }

    void CreateNewStream() {
        ResetStream();
        if (recognizer) {
            stream = SherpaOnnxCreateOnlineStream(recognizer);
        }
    }
};

Engine::Engine(const Config& config) : impl_(std::make_unique<Impl>()) {
    // 构建模型文件路径（Zipformer Transducer 需要三个 ONNX 文件）
    // 使用 fp32 版本，int8 版本文件名带 .int8 后缀
    const std::string encoder_path = config.model_dir + "/encoder-epoch-99-avg-1.onnx";
    const std::string decoder_path = config.model_dir + "/decoder-epoch-99-avg-1.onnx";
    const std::string joiner_path  = config.model_dir + "/joiner-epoch-99-avg-1.onnx";
    const std::string tokens_path  = config.model_dir + "/tokens.txt";

    // 初始化配置结构体
    SherpaOnnxOnlineRecognizerConfig recognizer_config;
    std::memset(&recognizer_config, 0, sizeof(recognizer_config));

    // 模型配置
    SherpaOnnxOnlineModelConfig model_config;
    std::memset(&model_config, 0, sizeof(model_config));

    // Zipformer Transducer 模型配置
    SherpaOnnxOnlineTransducerModelConfig transducer_config;
    std::memset(&transducer_config, 0, sizeof(transducer_config));
    transducer_config.encoder = encoder_path.c_str();
    transducer_config.decoder = decoder_path.c_str();
    transducer_config.joiner  = joiner_path.c_str();

    model_config.transducer = transducer_config;
    model_config.tokens = tokens_path.c_str();
    model_config.num_threads = config.num_threads;
    model_config.provider = "cpu";  // Windows 默认 CPU，iOS 可自动使用 CoreML
    model_config.debug = 0;
    model_config.modeling_unit = "cjkchar";  // 中文模型

    // 特征配置
    SherpaOnnxFeatureConfig feat_config;
    std::memset(&feat_config, 0, sizeof(feat_config));
    feat_config.sample_rate = config.sample_rate;
    feat_config.feature_dim = 80;  // Zipformer 默认特征维度

    recognizer_config.model_config = model_config;
    recognizer_config.feat_config = feat_config;
    recognizer_config.decoding_method = "greedy_search";
    recognizer_config.enable_endpoint = 1;
    recognizer_config.max_active_paths = 4;
    recognizer_config.rule1_min_trailing_silence = 2.4f;
    recognizer_config.rule2_min_trailing_silence = 1.2f;
    recognizer_config.rule3_min_utterance_length = 20.0f;

    // 创建识别器
    impl_->recognizer = SherpaOnnxCreateOnlineRecognizer(&recognizer_config);
    if (!impl_->recognizer) {
        std::cerr << "[Engine] 模型加载失败，请检查模型路径: " << config.model_dir << std::endl;
        return;
    }

    // 创建初始流
    impl_->CreateNewStream();
    if (!impl_->stream) {
        std::cerr << "[Engine] 识别流创建失败" << std::endl;
        return;
    }

    impl_->ready = true;
}

Engine::~Engine() = default;

Engine::Engine(Engine&&) noexcept = default;
Engine& Engine::operator=(Engine&&) noexcept = default;

void Engine::AcceptWaveform(const int16_t* samples, size_t count) {
    if (!impl_->ready || !impl_->stream) return;

    // 将 int16_t 转换为 float（范围 [-1.0, 1.0]）
    std::vector<float> float_samples(count);
    for (size_t i = 0; i < count; ++i) {
        float_samples[i] = samples[i] / 32768.0f;
    }

    SherpaOnnxOnlineStreamAcceptWaveform(
        impl_->stream,
        16000,  // sample_rate
        float_samples.data(),
        static_cast<int32_t>(count)
    );

    // 触发解码：缓冲区有足够数据时自动解码
    while (SherpaOnnxIsOnlineStreamReady(impl_->recognizer, impl_->stream)) {
        SherpaOnnxDecodeOnlineStream(impl_->recognizer, impl_->stream);
    }
}

bool Engine::IsEndpoint() const {
    if (!impl_->ready || !impl_->stream || !impl_->recognizer) return false;
    return SherpaOnnxOnlineStreamIsEndpoint(impl_->recognizer, impl_->stream) != 0;
}

Engine::Result Engine::GetResult() const {
    Result result;
    if (!impl_->ready || !impl_->stream || !impl_->recognizer) return result;

    const SherpaOnnxOnlineRecognizerResult* r =
        SherpaOnnxGetOnlineStreamResult(impl_->recognizer, impl_->stream);
    if (r && r->text) {
        result.text = r->text;
        result.is_final = false;
    }
    if (r) {
        SherpaOnnxDestroyOnlineRecognizerResult(r);
    }
    return result;
}

Engine::Result Engine::FinalizeStream() {
    Result result;
    if (!impl_->ready || !impl_->stream || !impl_->recognizer) return result;

    const SherpaOnnxOnlineRecognizerResult* r =
        SherpaOnnxGetOnlineStreamResult(impl_->recognizer, impl_->stream);
    if (r && r->text) {
        result.text = r->text;
        result.is_final = true;
    }
    if (r) {
        SherpaOnnxDestroyOnlineRecognizerResult(r);
    }

    // 重置流，准备识别下一句
    impl_->CreateNewStream();
    return result;
}

void Engine::InputFinished() {
    if (!impl_->ready || !impl_->stream) return;
    SherpaOnnxOnlineStreamInputFinished(impl_->stream);
}

bool Engine::IsReady() const {
    return impl_->ready;
}

} // namespace asr
