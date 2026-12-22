-keep class io.github.lsposed.disableflagsecure.DisableFlagSecure {
    public static void onProcessStart(java.lang.String, boolean);
}

# Natives registered by name from the Zygisk .so (RegisterNatives).
-keepclasseswithmembers,includedescriptorclasses class io.github.lsposed.disableflagsecure.hook.HookBridge {
    native <methods>;
}

# callback() is looked up by name via JNI; backup is part of the hook state.
-keep class io.github.lsposed.disableflagsecure.hook.HookContext {
    public <init>(...);
    public java.lang.Object callback(java.lang.Object[]);
    public java.lang.reflect.Method backup;
}

-repackageclasses
-allowaccessmodification
