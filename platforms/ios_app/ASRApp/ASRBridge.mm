#import "ASRBridge.h"

// C++ 头文件（仅在 .mm 文件中导入，不暴露给 Swift）
#include "asr_core/engine.h"
#include <memory>
#include <vector>

// 内部实现
@interface ASRBridge () {
    std::unique_ptr<asr::Engine> _engine;
    NSInteger _sentenceIndex;
}
@end

@implementation ASRBridge

#pragma mark - Lifecycle

+ (instancetype)sharedInstance {
    static ASRBridge *instance = nil;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        instance = [[self alloc] init];
    });
    return instance;
}

- (instancetype)init {
    self = [super init];
    if (self) {
        _sentenceIndex = 0;
    }
    return self;
}

- (void)dealloc {
    [self shutdown];
}

- (void)shutdown {
    if (_engine) {
        _engine.reset();
    }
}

#pragma mark - Properties

- (BOOL)isReady {
    return _engine != nullptr && _engine->IsReady();
}

#pragma mark - Initialization

- (BOOL)initializeWithModelDir:(NSString *)modelDir {
    [self shutdown];
    
    asr::Engine::Config config;
    config.model_dir = [modelDir UTF8String];
    config.language = "zh";
    config.use_itn = true;
    config.sample_rate = 16000;
    config.num_threads = 2;  // iOS 上建议用 2 线程，平衡性能和耗电
    
    _engine = std::make_unique<asr::Engine>(config);
    
    if (!_engine->IsReady()) {
        NSString *error = [NSString stringWithFormat:@"模型加载失败: %@", modelDir];
        NSLog(@"[ASRBridge] %@", error);
        if ([self.delegate respondsToSelector:@selector(asrBridge:didFailWithError:)]) {
            dispatch_async(dispatch_get_main_queue(), ^{
                [self.delegate asrBridge:self didFailWithError:error];
            });
        }
        return NO;
    }
    
    _sentenceIndex = 0;
    NSLog(@"[ASRBridge] 引擎初始化成功");
    return YES;
}

- (BOOL)initializeWithDefaultModelDir {
    NSArray *paths = NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES);
    NSString *cacheDir = paths.firstObject;
    NSString *modelDir = [cacheDir stringByAppendingPathComponent:@"asr_models/sherpa-onnx-sense-voice-small"];
    return [self initializeWithModelDir:modelDir];
}

#pragma mark - Audio Processing

- (void)acceptWaveform:(NSData *)samples sampleRate:(NSInteger)sampleRate {
    if (!_engine || !_engine->IsReady()) return;
    
    const int16_t *pcmData = static_cast<const int16_t *>(samples.bytes);
    size_t sampleCount = samples.length / sizeof(int16_t);
    
    _engine->AcceptWaveform(pcmData, sampleCount);
    
    // 检查端点，如果到达端点则获取结果
    if (_engine->IsEndpoint()) {
        [self finalizeCurrentStream];
    }
    
    // 获取中间结果（可选，用于实时显示）
    auto result = _engine->GetResult();
    if (!result.text.empty() && [self.delegate respondsToSelector:@selector(asrBridge:didUpdatePartialResult:)]) {
        NSString *text = [NSString stringWithUTF8String:result.text.c_str()];
        dispatch_async(dispatch_get_main_queue(), ^{
            [self.delegate asrBridge:self didUpdatePartialResult:text];
        });
    }
}

- (void)acceptFloatWaveform:(NSData *)floats sampleRate:(NSInteger)sampleRate {
    if (!_engine || !_engine->IsReady()) return;
    
    const float *floatData = static_cast<const float *>(floats.bytes);
    size_t floatCount = floats.length / sizeof(float);
    
    // float [-1.0, 1.0] -> int16_t [-32768, 32767]
    std::vector<int16_t> intSamples(floatCount);
    for (size_t i = 0; i < floatCount; ++i) {
        float clamped = floatData[i];
        if (clamped > 1.0f) clamped = 1.0f;
        if (clamped < -1.0f) clamped = -1.0f;
        intSamples[i] = static_cast<int16_t>(clamped * 32767.0f);
    }
    
    _engine->AcceptWaveform(intSamples.data(), intSamples.size());
    
    // 检查端点
    if (_engine->IsEndpoint()) {
        [self finalizeCurrentStream];
    }
    
    // 中间结果
    auto result = _engine->GetResult();
    if (!result.text.empty() && [self.delegate respondsToSelector:@selector(asrBridge:didUpdatePartialResult:)]) {
        NSString *text = [NSString stringWithUTF8String:result.text.c_str()];
        dispatch_async(dispatch_get_main_queue(), ^{
            [self.delegate asrBridge:self didUpdatePartialResult:text];
        });
    }
}

- (BOOL)isEndpoint {
    if (!_engine || !_engine->IsReady()) return NO;
    return _engine->IsEndpoint() ? YES : NO;
}

- (void)finalizeCurrentStream {
    if (!_engine || !_engine->IsReady()) return;
    
    auto result = _engine->FinalizeStream();
    if (!result.text.empty()) {
        _sentenceIndex++;
        NSString *text = [NSString stringWithUTF8String:result.text.c_str()];
        NSLog(@"[ASRBridge] 句子 %ld: %@", (long)_sentenceIndex, text);
        
        if ([self.delegate respondsToSelector:@selector(asrBridge:didRecognizeSentence:sentenceIndex:)]) {
            dispatch_async(dispatch_get_main_queue(), ^{
                [self.delegate asrBridge:self didRecognizeSentence:text sentenceIndex:self->_sentenceIndex];
            });
        }
    }
}

- (void)inputFinished {
    if (!_engine || !_engine->IsReady()) return;
    
    _engine->InputFinished();
    
    // 获取最后结果
    auto result = _engine->FinalizeStream();
    if (!result.text.empty()) {
        _sentenceIndex++;
        NSString *text = [NSString stringWithUTF8String:result.text.c_str()];
        NSLog(@"[ASRBridge] 最终句子 %ld: %@", (long)_sentenceIndex, text);
        
        if ([self.delegate respondsToSelector:@selector(asrBridge:didRecognizeSentence:sentenceIndex:)]) {
            dispatch_async(dispatch_get_main_queue(), ^{
                [self.delegate asrBridge:self didRecognizeSentence:text sentenceIndex:self->_sentenceIndex];
            });
        }
    }
    
    if ([self.delegate respondsToSelector:@selector(asrBridgeDidFinish:)]) {
        dispatch_async(dispatch_get_main_queue(), ^{
            [self.delegate asrBridgeDidFinish:self];
        });
    }
}

@end
