# ProGuard rules for ASR Engine

# Keep JNI classes
-keep class com.asr.engine.ASRBridge {
    native <methods>;
}

# Keep Compose
-keep class androidx.compose.** { *; }
