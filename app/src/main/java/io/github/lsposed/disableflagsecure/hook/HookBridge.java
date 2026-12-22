package io.github.lsposed.disableflagsecure.hook;

import java.lang.reflect.Method;

// Native methods registered from the Zygisk library at process start.
public final class HookBridge {
    private HookBridge() {
    }

    // Returns the backup method, or null on failure.
    public static native Method hookMethod(Method target, HookContext context);

    public static native boolean deoptimize(Method method);
}
