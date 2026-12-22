// JNI natives backing io.github.lsposed.disableflagsecure.hook.HookBridge.
#include <jni.h>

#include <android/log.h>
#include "lsplant.hpp"

#define LOG_TAG "DisableFlagSecure"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace {

void ClearException(JNIEnv *env, const char *what) {
    if (!env->ExceptionCheck()) return;
    env->ExceptionDescribe();
    env->ExceptionClear();
    LOGE("exception in %s", what);
}

// static Method hookMethod(Method target, HookContext ctx)
jobject HookMethod(JNIEnv *env, jclass, jobject target, jobject context) {
    if (!target || !context) return nullptr;

    jclass contextClass = env->GetObjectClass(context);
    if (!contextClass) return nullptr;
    // LSPlant invokes `Object callback(Object[])` on the hooker object (lsplant.cc:400).
    jmethodID callback = env->GetMethodID(contextClass, "callback",
                                          "([Ljava/lang/Object;)Ljava/lang/Object;");
    if (!callback) {
        ClearException(env, "GetMethodID HookContext.callback");
        env->DeleteLocalRef(contextClass);
        return nullptr;
    }

    jclass methodClass = env->FindClass("java/lang/reflect/Method");
    jobject callbackMethod = nullptr;
    if (methodClass) {
        callbackMethod = env->ToReflectedMethod(contextClass, callback, JNI_FALSE);
    }
    env->DeleteLocalRef(contextClass);
    if (methodClass) env->DeleteLocalRef(methodClass);
    if (!callbackMethod) {
        ClearException(env, "ToReflectedMethod");
        return nullptr;
    }

    jobject backup = lsplant::Hook(env, target, context, callbackMethod);
    env->DeleteLocalRef(callbackMethod);
    if (!backup) {
        LOGE("lsplant::Hook failed");
        return nullptr;
    }
    return backup;
}

// static boolean deoptimize(Method method)
jboolean DeoptimizeMethod(JNIEnv *env, jclass, jobject method) {
    if (!method) return JNI_FALSE;
    return lsplant::Deoptimize(env, method) ? JNI_TRUE : JNI_FALSE;
}

const JNINativeMethod kMethods[] = {
        {"hookMethod", "(Ljava/lang/reflect/Method;Lio/github/lsposed/disableflagsecure/hook/HookContext;)Ljava/lang/reflect/Method;",
         reinterpret_cast<void *>(HookMethod)},
        {"deoptimize", "(Ljava/lang/reflect/Method;)Z", reinterpret_cast<void *>(DeoptimizeMethod)},
};

}  // namespace

bool RegisterHookBridgeNatives(JNIEnv *env, jclass hookBridge) {
    jint rc = env->RegisterNatives(hookBridge, kMethods, sizeof(kMethods) / sizeof(kMethods[0]));
    if (rc != JNI_OK) {
        ClearException(env, "RegisterNatives HookBridge");
        LOGE("RegisterNatives HookBridge failed (%d)", rc);
        return false;
    }
    return true;
}
