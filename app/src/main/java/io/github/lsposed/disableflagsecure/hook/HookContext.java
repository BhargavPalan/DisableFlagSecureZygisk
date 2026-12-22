package io.github.lsposed.disableflagsecure.hook;

import java.lang.reflect.Method;

// Callback receiver passed to LSPlant; native side fills in backup after hooking.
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

    // LSPlant callback: args[0] is `this` for instance methods.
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
