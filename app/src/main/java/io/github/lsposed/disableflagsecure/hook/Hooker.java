package io.github.lsposed.disableflagsecure.hook;

/**
 * Replacement for the libxposed {@code Hooker} interface: receives a {@link Chain} whenever the
 * hooked method is invoked and decides whether/how to proceed.
 */
public interface Hooker {
    Object intercept(Chain chain) throws Throwable;
}
