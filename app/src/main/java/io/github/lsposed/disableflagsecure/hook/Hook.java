package io.github.lsposed.disableflagsecure.hook;

import java.lang.reflect.Executable;
import java.lang.reflect.Method;

/**
 * Stand-in for the libxposed {@code XposedModule.hook(...)} builder API.
 */
public final class Hook {
    private Hook() {
    }

    public static Builder hook(Executable executable) {
        if (!(executable instanceof Method)) {
            throw new IllegalArgumentException("not a method: " + executable);
        }
        return new Builder((Method) executable);
    }

    public static boolean deoptimize(Method method) {
        return HookBridge.deoptimize(method);
    }

    public static final class Builder {
        private final Method method;

        Builder(Method method) {
            this.method = method;
        }

        /** Compatibility no-op (libxposed hot-reload hook ids are gone in the Zygisk port). */
        public Builder setId(String id) {
            return this;
        }

        public Builder intercept(Hooker hooker) {
            HookContext context = new HookContext(method, hooker);
            Method backup = HookBridge.hookMethod(method, context);
            if (backup == null) {
                throw new IllegalStateException("failed to hook " + method);
            }
            try {
                backup.setAccessible(true);
            } catch (Throwable ignored) {
            }
            context.backup = backup;
            return this;
        }
    }
}
