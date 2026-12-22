package io.github.lsposed.disableflagsecure.hook;

import java.lang.reflect.Method;

/**
 * Native entry points into the Zygisk .so (registered via RegisterNatives at process start).
 */
public final class HookBridge {
    private HookBridge() {
    }

    /**
     * Hook {@code target} with {@code context}'s callback; returns the backup method that
     * invokes the original implementation, or {@code null} on failure.
     */
    public static native Method hookMethod(Method target, HookContext context);

    /** Deoptimize a method so inline caches/callers don't bypass the hook. */
    public static native boolean deoptimize(Method method);
}
