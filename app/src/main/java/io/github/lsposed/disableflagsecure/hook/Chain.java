package io.github.lsposed.disableflagsecure.hook;

import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.util.Arrays;
import java.util.List;

// Invocation chain for a hooked method; args never include `this`.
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
        try {
            return backup.invoke(isStatic ? null : thisObject, newArgs);
        } catch (InvocationTargetException e) {
            Throwable cause = e.getCause();
            throw cause != null ? cause : e;
        }
    }
}
