#include <jni.h>
#include <cstring>
#include <memory>
#include <vector>

#include "asr_core/engine.h"

// 辅助函数：将 jstring 转换为 std::string
static std::string jstringToString(JNIEnv* env, jstring jstr) {
    if (!jstr) return "";
    const char* chars = env->GetStringUTFChars(jstr, nullptr);
    std::string result(chars);
    env->ReleaseStringUTFChars(jstr, chars);
    return result;
}

// 辅助函数：将 std::string 转换为 jstring
static jstring stringToJString(JNIEnv* env, const std::string& str) {
    return env->NewStringUTF(str.c_str());
}

// ===== JNI 方法实现 =====

extern "C" {

JNIEXPORT jlong JNICALL
Java_com_asr_engine_ASRBridge_nativeInitialize(JNIEnv* env, jobject thiz, jstring modelDir) {
    std::string dir = jstringToString(env, modelDir);
    
    asr::Engine::Config config;
    config.model_dir = dir;
    config.language = "zh";
    config.use_itn = true;
    config.sample_rate = 16000;
    config.num_threads = 2;  // 移动端建议 2 线程
    
    auto* engine = new asr::Engine(config);
    if (!engine->IsReady()) {
        delete engine;
        return 0;
    }
    
    return reinterpret_cast<jlong>(engine);
}

JNIEXPORT void JNICALL
Java_com_asr_engine_ASRBridge_nativeDestroy(JNIEnv* env, jobject thiz, jlong handle) {
    auto* engine = reinterpret_cast<asr::Engine*>(handle);
    if (engine) {
        delete engine;
    }
}

JNIEXPORT void JNICALL
Java_com_asr_engine_ASRBridge_nativeAcceptWaveform(JNIEnv* env, jobject thiz,
                                                     jlong handle, jshortArray samples) {
    auto* engine = reinterpret_cast<asr::Engine*>(handle);
    if (!engine || !engine->IsReady()) return;
    
    jsize len = env->GetArrayLength(samples);
    jshort* pcmData = env->GetShortArrayElements(samples, nullptr);
    
    engine->AcceptWaveform(reinterpret_cast<const int16_t*>(pcmData), len);
    
    env->ReleaseShortArrayElements(samples, pcmData, JNI_ABORT);
}

JNIEXPORT void JNICALL
Java_com_asr_engine_ASRBridge_nativeAcceptFloatWaveform(JNIEnv* env, jobject thiz,
                                                          jlong handle, jfloatArray floats) {
    auto* engine = reinterpret_cast<asr::Engine*>(handle);
    if (!engine || !engine->IsReady()) return;
    
    jsize len = env->GetArrayLength(floats);
    jfloat* floatData = env->GetFloatArrayElements(floats, nullptr);
    
    // float [-1.0, 1.0] -> int16_t
    std::vector<int16_t> intSamples(len);
    for (jsize i = 0; i < len; ++i) {
        float clamped = floatData[i];
        if (clamped > 1.0f) clamped = 1.0f;
        if (clamped < -1.0f) clamped = -1.0f;
        intSamples[i] = static_cast<int16_t>(clamped * 32767.0f);
    }
    
    engine->AcceptWaveform(intSamples.data(), intSamples.size());
    
    env->ReleaseFloatArrayElements(floats, floatData, JNI_ABORT);
}

JNIEXPORT jboolean JNICALL
Java_com_asr_engine_ASRBridge_nativeIsEndpoint(JNIEnv* env, jobject thiz, jlong handle) {
    auto* engine = reinterpret_cast<asr::Engine*>(handle);
    if (!engine || !engine->IsReady()) return JNI_FALSE;
    return engine->IsEndpoint() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jstring JNICALL
Java_com_asr_engine_ASRBridge_nativeFinalizeStream(JNIEnv* env, jobject thiz, jlong handle) {
    auto* engine = reinterpret_cast<asr::Engine*>(handle);
    if (!engine || !engine->IsReady()) return nullptr;
    
    auto result = engine->FinalizeStream();
    if (result.text.empty()) return nullptr;
    
    return stringToJString(env, result.text);
}

JNIEXPORT jstring JNICALL
Java_com_asr_engine_ASRBridge_nativeGetPartialResult(JNIEnv* env, jobject thiz, jlong handle) {
    auto* engine = reinterpret_cast<asr::Engine*>(handle);
    if (!engine || !engine->IsReady()) return nullptr;
    
    auto result = engine->GetResult();
    if (result.text.empty()) return nullptr;
    
    return stringToJString(env, result.text);
}

JNIEXPORT void JNICALL
Java_com_asr_engine_ASRBridge_nativeInputFinished(JNIEnv* env, jobject thiz, jlong handle) {
    auto* engine = reinterpret_cast<asr::Engine*>(handle);
    if (!engine || !engine->IsReady()) return;
    
    engine->InputFinished();
}

} // extern "C"
