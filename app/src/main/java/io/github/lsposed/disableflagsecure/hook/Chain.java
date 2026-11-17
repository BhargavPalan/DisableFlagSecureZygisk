package io.github.lsposed.disableflagsecure.hook;

import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.util.Arrays;
import java.util.List;

/**
 * Invocation chain of a hooked method. Mirrors the libxposed {@code Chain} semantics:
 * {@link #getArg(int)} and {@link #getArgs()} never include {@code this}, and
 * {@link #proceed(Object[])} takes the declared arguments only (without {@code this}).
 */
public final class Chain {
    private final Method target;
    private final Method backup;
    private final Object thisObject;
    private final Object[] args;
    private final boolean isStatic;

    Chain(Method target, Method backup, Object thisObject, Object[] args) {
        this.target = target;
        this.backup = backup;
        this.thisObject = thisObject;
        this.args = args;
        this.isStatic = Modifier.isStatic(target.getModifiers());
    }

    public Object getThisObject() {
        return thisObject;
    }

    public Object getArg(int index) {
        return args[index];
    }

    public List<Object> getArgs() {
        return Arrays.asList(args);
    }

    public Object proceed() throws Throwable {
        return invoke(args);
    }

    public Object proceed(Object[] newArgs) throws Throwable {
        return invoke(newArgs);
    }

    private Object invoke(Object[] newArgs) throws Throwable {
        Object[] fullArgs;
        if (isStatic) {
            fullArgs = newArgs;
        } else {
            // The LSPlant backup method is static but keeps `this` as its first parameter.
            fullArgs = new Object[newArgs.length + 1];
            fullArgs[0] = thisObject;
            System.arraycopy(newArgs, 0, fullArgs, 1, newArgs.length);
        }
        try {
            return backup.invoke(null, fullArgs);
        } catch (InvocationTargetException e) {
            Throwable cause = e.getCause();
            throw cause != null ? cause : e;
        }
    }
}
