#include <jni.h>
#include <android/asset_manager.h>
#include <android/asset_manager_jni.h>

#include <string>
#include <vector>

#include "opus_mt.h"

static std::string jstringToString(JNIEnv* env, jstring jstr) {
    if (!jstr) return "";
    const char* chars = env->GetStringUTFChars(jstr, nullptr);
    std::string result(chars ? chars : "");
    if (chars) env->ReleaseStringUTFChars(jstr, chars);
    return result;
}

static jstring stringToJString(JNIEnv* env, const std::string& str) {
    return env->NewStringUTF(str.c_str());
}

// 从 APK assets 读取整个文件（OPUS-MT 模型不拷贝到应用私有目录，节省 /data 空间）
class AndroidAssetReader : public opusmt::AssetReader {
public:
    explicit AndroidAssetReader(AAssetManager* mgr) : mgr_(mgr) {}

    bool readWhole(const std::string& assetPath, std::string& out) override {
        if (!mgr_) return false;
        AAsset* a = AAssetManager_open(mgr_, assetPath.c_str(), AASSET_MODE_BUFFER);
        if (!a) return false;
        size_t len = (size_t)AAsset_getLength(a);
        out.resize(len);
        size_t total = 0;
        while (total < len) {
            int n = AAsset_read(a, &out[total], len - total);
            if (n <= 0) break;
            total += (size_t)n;
        }
        AAsset_close(a);
        return total == len;
    }

private:
    AAssetManager* mgr_;
};

extern "C" {

// 加载 zh-en 模型（首次约 1~3 秒，必须在后台线程调用）
JNIEXPORT jlong JNICALL
Java_com_asr_engine_MTBridge_nativeInit(JNIEnv* env, jobject thiz, jobject assetManager, jstring modelDir) {
    AAssetManager* mgr = AAssetManager_fromJava(env, assetManager);
    if (!mgr) return 0;
    std::string dir = jstringToString(env, modelDir);
    AndroidAssetReader reader(mgr);
    opusmt::OpusMt* mt = new opusmt::OpusMt();
    if (!mt->Load(&reader, dir)) {
        delete mt;
        return 0;
    }
    return reinterpret_cast<jlong>(mt);
}

JNIEXPORT jstring JNICALL
Java_com_asr_engine_MTBridge_nativeTranslate(JNIEnv* env, jobject thiz, jlong handle, jstring text) {
    opusmt::OpusMt* mt = reinterpret_cast<opusmt::OpusMt*>(handle);
    if (!mt || !mt->IsReady()) return nullptr;
    std::string in = jstringToString(env, text);
    std::string out = mt->Translate(in, 128);
    return stringToJString(env, out);
}

JNIEXPORT void JNICALL
Java_com_asr_engine_MTBridge_nativeDestroy(JNIEnv* env, jobject thiz, jlong handle) {
    opusmt::OpusMt* mt = reinterpret_cast<opusmt::OpusMt*>(handle);
    if (mt) delete mt;
}

JNIEXPORT jstring JNICALL
Java_com_asr_engine_MTBridge_nativeOrtVersion(JNIEnv* env, jobject thiz) {
    return stringToJString(env, opusmt::OpusMt::Version());
}

}  // extern "C"