#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@class ASRBridge;

// 识别结果回调协议
@protocol ASRBridgeDelegate <NSObject>

@optional
// 识别到完整句子时的回调
- (void)asrBridge:(ASRBridge *)bridge didRecognizeSentence:(NSString *)text sentenceIndex:(NSInteger)index;

// 中间结果回调（实时显示）
- (void)asrBridge:(ASRBridge *)bridge didUpdatePartialResult:(NSString *)text;

// 错误回调
- (void)asrBridge:(ASRBridge *)bridge didFailWithError:(NSString *)errorMessage;

// 识别完成回调
- (void)asrBridgeDidFinish:(ASRBridge *)bridge;

@end

// iOS 桥接层：Objective-C 接口，内部封装 C++ ASR 引擎
@interface ASRBridge : NSObject

@property (nonatomic, weak, nullable) id<ASRBridgeDelegate> delegate;

// 引擎是否就绪
@property (nonatomic, readonly) BOOL isReady;

// 单例访问（可选，也可直接 alloc/init）
+ (instancetype)sharedInstance;

// 初始化引擎（指定模型目录）
// modelDir: 模型所在目录的绝对路径（包含 model.onnx, tokens.txt, sense-voice.yaml）
- (BOOL)initializeWithModelDir:(NSString *)modelDir;

// 使用默认模型目录初始化
// 默认路径: <App>/Library/Caches/asr_models/sherpa-onnx-sense-voice-small
- (BOOL)initializeWithDefaultModelDir;

// 流式送入音频数据
// samples: int16_t PCM 数据（16kHz, mono）
// 从 AVAudioEngine 获取的 float 数据需先转换为 int16_t
- (void)acceptWaveform:(NSData *)samples sampleRate:(NSInteger)sampleRate;

// 更方便的接口：直接送入 float 数组（内部自动转换为 int16_t）
// floats: 32-bit float PCM 数据，范围 [-1.0, 1.0]
- (void)acceptFloatWaveform:(NSData *)floats sampleRate:(NSInteger)sampleRate;

// 检查是否到达句子端点
- (BOOL)isEndpoint;

// 强制结束当前句子，获取结果并重置流
- (void)finalizeCurrentStream;

// 标记输入结束（用于文件识别场景）
- (void)inputFinished;

// 释放引擎资源
- (void)shutdown;

@end

NS_ASSUME_NONNULL_END
