package io.github.lsposed.disableflagsecure.hook;

public interface Hooker {
    Object intercept(Chain chain) throws Throwable;
}
