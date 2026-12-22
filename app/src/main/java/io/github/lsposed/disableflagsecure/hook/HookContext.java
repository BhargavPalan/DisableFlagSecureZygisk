package io.github.lsposed.disableflagsecure.hook;

import java.lang.reflect.Method;

/**
 * The hooker object handed to LSPlant as the callback receiver. {@link #backup} is filled in by
 * the native side right after the hook is installed.
 */
public final class HookContext {
    public final Method target;
    public final Hooker hooker;
    public final boolean isStatic;
    public volatile Method backup;

    public HookContext(Method target, Hooker hooker) {
        this.target = target;
        this.hooker = hooker;
        this.isStatic = java.lang.reflect.Modifier.isStatic(target.getModifiers());
    }

    /**
     * Signature required by LSPlant: {@code Object callback(Object[] args)}.
     * {@code args[0]} is {@code this} for instance methods and absent for static methods.
     */
    public Object callback(Object[] args) throws Throwable {
        Object thisObject;
        Object[] params;
        if (isStatic) {
            thisObject = null;
            params = args;
        } else {
            thisObject = args[0];
            params = new Object[args.length - 1];
            System.arraycopy(args, 1, params, 0, params.length);
        }
        Method backupMethod = backup;
        if (backupMethod == null) {
            throw new IllegalStateException("backup not initialized for " + target);
        }
        return hooker.intercept(new Chain(target, backupMethod, thisObject, params));
    }
}
