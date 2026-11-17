package io.github.lsposed.disableflagsecure;

import android.annotation.SuppressLint;
import android.content.pm.ApplicationInfo;
import android.hardware.display.DisplayManager;
import android.os.Build;
import android.util.Log;
import android.view.SurfaceControl;

import androidx.annotation.RequiresApi;

import java.lang.reflect.Executable;
import java.lang.reflect.Method;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.function.BiConsumer;
import java.util.function.BiPredicate;

import io.github.lsposed.disableflagsecure.hook.Hook;
import io.github.lsposed.disableflagsecure.hook.Hooker;

@SuppressLint({"PrivateApi", "BlockedPrivateApi"})
public class DisableFlagSecure {
    private static final String TAG = "DisableFlagSecure";
    private static final String SYSTEMUI = "com.android.systemui";
    private static final String OPLUS_APPPLATFORM = "com.oplus.appplatform";
    private static final String OPLUS_SCREENSHOT = "com.oplus.screenshot";
    private static final String FLYME_SYSTEMUIEX = "com.flyme.systemuiex";
    private static final String MIUI_SCREENSHOT = "com.miui.screenshot";
    private static final String OPLUS_SCREENRECORDER = "com.oplus.screenrecorder";

    private static final DisableFlagSecure INSTANCE = new DisableFlagSecure();

    /**
     * Entry point called by the Zygisk loader after the embedded dex is loaded.
     *
     * @param processName    base process name (':'-suffixed part stripped)
     * @param isSystemServer whether this process is system_server
     */
    public static void onProcessStart(String processName, boolean isSystemServer) {
        try {
            if (isSystemServer) {
                INSTANCE.onSystemServerStarting();
            } else {
                INSTANCE.onAppStarting(processName);
            }
        } catch (Throwable t) {
            log(Log.ERROR, TAG, "bootstrap failed", t);
        }
    }

    private void onSystemServerStarting() {
        ClassLoader classLoader;
        try {
            // The system server class loader does not exist yet at this point:
            // calling getOrCreateSystemServerClassLoader() early populates ZygoteInit's
            // static cache, which handleSystemServerProcess() reuses afterwards.
            Class<?> zygoteInit = Class.forName("com.android.internal.os.ZygoteInit");
            var method = zygoteInit.getDeclaredMethod("getOrCreateSystemServerClassLoader");
            method.setAccessible(true);
            classLoader = (ClassLoader) method.invoke(null);
        } catch (Throwable t) {
            log(Log.ERROR, TAG, "get system server class loader failed", t);
            return;
        }
        if (classLoader == null) {
            log(Log.ERROR, TAG, "system server class loader is null");
            return;
        }

        try {
            deoptimizeSystemServer(classLoader);
        } catch (Throwable t) {
            log(Log.ERROR, TAG, "deoptimize system server failed", t);
        }

        hookSystemServer(classLoader);
    }

    private void onAppStarting(String processName) {
        try {
            Class<?> activityThreadClass = Class.forName("android.app.ActivityThread");
            Class<?> appBindDataClass = Class.forName("android.app.ActivityThread$AppBindData");
            var infoField = appBindDataClass.getDeclaredField("info");
            infoField.setAccessible(true);
            var appInfoField = appBindDataClass.getDeclaredField("appInfo");
            appInfoField.setAccessible(true);
            var handleBindApplication = activityThreadClass.getDeclaredMethod(
                    "handleBindApplication", appBindDataClass);
            handleBindApplication.setAccessible(true);

            Hook.hook(handleBindApplication).intercept(chain -> {
                var data = chain.getArg(0);
                String packageName = processName;
                ClassLoader classLoader = null;
                try {
                    var appInfo = (ApplicationInfo) appInfoField.get(data);
                    if (appInfo != null && appInfo.packageName != null) {
                        packageName = appInfo.packageName;
                    }
                    var loadedApk = infoField.get(data);
                    if (loadedApk != null) {
                        var getClassLoader = loadedApk.getClass().getMethod("getClassLoader");
                        classLoader = (ClassLoader) getClassLoader.invoke(loadedApk);
                    }
                } catch (Throwable t) {
                    log(Log.ERROR, TAG, "resolve app class loader failed", t);
                }
                if (classLoader != null) {
                    try {
                        hookPackage(packageName, classLoader);
                    } catch (Throwable t) {
                        log(Log.ERROR, TAG, "hook package failed", t);
                    }
                }
                return chain.proceed();
            });
        } catch (Throwable t) {
            log(Log.ERROR, TAG, "hook handleBindApplication failed", t);
        }
    }

    private void hookSystemServer(ClassLoader classLoader) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.VANILLA_ICE_CREAM) {
            // Screen record detection (V~Baklava)
            try {
                hookWindowManagerService(classLoader);
            } catch (Throwable t) {
                log(Log.ERROR, TAG, "hook WindowManagerService failed", t);
            }
            try {
                hookScreenRecordingCallbackController(classLoader);
            } catch (ClassNotFoundException ignored) {
            } catch (Throwable t) {
                log(Log.ERROR, TAG, "hook ScreenRecordingCallbackController failed", t);
            }
        }

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            // Screenshot detection (U~Baklava)
            try {
                hookActivityTaskManagerService(classLoader);
            } catch (Throwable t) {
                log(Log.ERROR, TAG, "hook ActivityTaskManagerService failed", t);
            }
            try {
                hookActivityRecord(classLoader);
            } catch (Throwable t) {
                log(Log.ERROR, TAG, "hook ActivityRecord failed", t);
            }
            try {
                hookNotifyScreenshotListeners(classLoader);
            } catch (Throwable t) {
                log(Log.ERROR, TAG, "hook notifyScreenshotListeners failed", t);
            }

            // Xiaomi HyperOS (U~Baklava)
            // OS2.0.300.1.WOCCNXM
            try {
                hookHyperOS(classLoader);
            } catch (ClassNotFoundException ignored) {
            } catch (Throwable t) {
                log(Log.ERROR, TAG, "hook HyperOS failed", t);
            }
        }

        // ScreenCapture in WindowManagerService (S~Baklava)
        try {
            hookScreenCapture(classLoader);
        } catch (Throwable t) {
            log(Log.ERROR, TAG, "hook ScreenCapture failed", t);
        }

        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            // Blackout permission check (S~T)
            try {
                hookActivityManagerService(classLoader);
            } catch (Throwable t) {
                log(Log.ERROR, TAG, "hook ActivityManagerService failed", t);
            }
        }

        // WifiDisplay (S~Baklava) / OverlayDisplay (S~Baklava) / VirtualDisplay (U~Baklava)
        try {
            hookDisplayControl(classLoader);
        } catch (Throwable t) {
            log(Log.ERROR, TAG, "hook DisplayControl failed", t);
        }

        // VirtualDisplay with MediaProjection (S~Baklava)
        try {
            hookVirtualDisplayAdapter(classLoader);
        } catch (Throwable t) {
            log(Log.ERROR, TAG, "hook VirtualDisplayAdapter failed", t);
        }

        // OneUI
        try {
            hookScreenshotHardwareBuffer(classLoader);
        } catch (Throwable t) {
            if (!(t instanceof ClassNotFoundException)) {
                log(Log.ERROR, TAG, "hook ScreenshotHardwareBuffer failed", t);
            }
        }
        try {
            hookOneUI(classLoader);
        } catch (Throwable t) {
            if (!(t instanceof ClassNotFoundException)) {
                log(Log.ERROR, TAG, "hook OneUI failed", t);
            }
        }

        // secureLocked flag
        try {
            // Screenshot
            hookWindowState(classLoader);
        } catch (Throwable t) {
            log(Log.ERROR, TAG, "hook WindowState failed", t);
        }

        // oplus dumpsys
        // dumpsys window screenshot systemQuickTileScreenshotOut display_id=0
        try {
            hookOplus(classLoader);
        } catch (Throwable t) {
            if (!(t instanceof ClassNotFoundException)) {
                log(Log.ERROR, TAG, "hook Oplus failed", t);
            }
        }
    }

    private void hookPackage(String packageName, ClassLoader classLoader) {
        switch (packageName) {
            case OPLUS_SCREENSHOT:
                // Oplus Screenshot 15.0.0
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.VANILLA_ICE_CREAM) {
                    try {
                        hookOplusScreenCapture(classLoader);
                    } catch (Throwable t) {
                        if (!(t instanceof ClassNotFoundException)) {
                            log(Log.ERROR, TAG, "hook OplusScreenCapture failed", t);
                        }
                    }
                }
                try {
                    hookOplusHardwareBuffer(classLoader);
                } catch (Throwable t) {
                    if (!(t instanceof ClassNotFoundException)) {
                        log(Log.ERROR, TAG, "hook Oplus ScreenshotHardwareBuffer failed", t);
                    }
                }
            case FLYME_SYSTEMUIEX:
            case OPLUS_APPPLATFORM:
                // Flyme SystemUI Ext 10.3.0
                // OPlus AppPlatform 13.1.0 / 14.0.0
                try {
                    hookScreenshotHardwareBuffer(classLoader);
                } catch (Throwable t) {
                    if (!(t instanceof ClassNotFoundException)) {
                        log(Log.ERROR, TAG, "hook ScreenshotHardwareBuffer failed", t);
                    }
                }
            case SYSTEMUI:
            case MIUI_SCREENSHOT:
                if (OPLUS_APPPLATFORM.equals(packageName) || OPLUS_SCREENSHOT.equals(packageName) ||
                        Build.VERSION.SDK_INT < Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                    // ScreenCapture in App (S~T) (OPlus S~V)
                    // TODO: test Oplus Baklava
                    try {
                        hookScreenCapture(classLoader);
                    } catch (Throwable t) {
                        log(Log.ERROR, TAG, "hook ScreenCapture failed", t);
                    }
                }
                break;
            case OPLUS_SCREENRECORDER:
                try {
                    hookOplusHardwareBuffer(classLoader);
                } catch (Throwable t) {
                    if (!(t instanceof ClassNotFoundException)) {
                        log(Log.ERROR, TAG, "hook Oplus ScreenshotHardwareBuffer failed", t);
                    }
                }
                try {
                    hookOplusInfoMonitor(classLoader);
                } catch (Throwable t) {
                    if (!(t instanceof ClassNotFoundException)) {
                        log(Log.ERROR, TAG, "hook OplusInfoMonitor failed", t);
                    }
                }
                break;
            default:
                // NOTE: the original misuse dialog (hookOnResume) is gone in the Zygisk port;
                // the scope is enforced natively in the module.
                break;
        }
    }

    private void deoptimizeSystemServer(ClassLoader classLoader) throws ClassNotFoundException {
        deoptimizeMethods(
                classLoader.loadClass("com.android.server.wm.WindowStateAnimator"),
                "createSurfaceLocked");

        deoptimizeMethods(
                classLoader.loadClass("com.android.server.wm.WindowManagerService"),
                "relayoutWindow");

        for (int i = 0; i < 20; i++) {
            try {
                var clazz = classLoader.loadClass("com.android.server.wm.RootWindowContainer$$ExternalSyntheticLambda" + i);
                if (BiConsumer.class.isAssignableFrom(clazz)) {
                    deoptimizeMethods(clazz, "accept");
                }
            } catch (ClassNotFoundException ignored) {
            }
            try {
                var clazz = classLoader.loadClass("com.android.server.wm.DisplayContent$" + i);
                if (BiPredicate.class.isAssignableFrom(clazz)) {
                    deoptimizeMethods(clazz, "test");
                }
            } catch (ClassNotFoundException ignored) {
            }
        }
    }

    private void deoptimizeMethods(Class<?> clazz, String... names) {
        var list = Arrays.asList(names);
        Arrays.stream(clazz.getDeclaredMethods())
                .filter(method -> list.contains(method.getName()))
                .forEach(this::deoptimize);
    }

    private void deoptimize(Method method) {
        Hook.deoptimize(method);
    }

    private void hookWindowState(ClassLoader classLoader) throws ClassNotFoundException, NoSuchMethodException {
        var windowStateClazz = classLoader.loadClass("com.android.server.wm.WindowState");
        var systemServerCl = windowStateClazz.getClassLoader();
        var isSecureLockedMethod = windowStateClazz.getDeclaredMethod("isSecureLocked");
        hookE(isSecureLockedMethod).intercept(chain -> {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                var walker = StackWalker.getInstance(StackWalker.Option.RETAIN_CLASS_REFERENCE);
                var match = walker.walk(frames -> frames
                        .anyMatch(frame -> frame.getDeclaringClass() != null &&
                                frame.getDeclaringClass().getClassLoader() == systemServerCl &&
                                (frame.getMethodName().equals("setInitialSurfaceControlProperties") ||
                                        frame.getMethodName().equals("createSurfaceLocked"))));
                if (match) return chain.proceed();
            } else {
                var stackTrace = new Throwable().getStackTrace();
                for (var frame : stackTrace) {
                    var name = frame.getMethodName();
                    try {
                        if ((name.equals("setInitialSurfaceControlProperties") ||
                                name.equals("createSurfaceLocked")) &&
                                classLoader.loadClass(frame.getClassName()).getClassLoader() == systemServerCl) {
                            return chain.proceed();
                        }
                    } catch (ClassNotFoundException ignored) {
                    }
                }
            }
            return false;
        });
    }

    private void hookScreenCapture(ClassLoader classLoader) throws ClassNotFoundException, NoSuchFieldException {
        Class<?> screenCaptureClazz;
        Class<?> captureArgsClazz;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.BAKLAVA && Build.VERSION.SDK_INT_FULL >= Build.VERSION_CODES_FULL.BAKLAVA_1) {
            screenCaptureClazz = classLoader.loadClass("android.window.ScreenCaptureInternal");
            captureArgsClazz = classLoader.loadClass("android.window.ScreenCaptureInternal$CaptureArgs");
        } else if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            screenCaptureClazz = classLoader.loadClass("android.window.ScreenCapture");
            captureArgsClazz = classLoader.loadClass("android.window.ScreenCapture$CaptureArgs");
        } else {
            screenCaptureClazz = SurfaceControl.class;
            captureArgsClazz = classLoader.loadClass("android.view.SurfaceControl$CaptureArgs");
        }
        var captureSecureLayersField = captureArgsClazz.getDeclaredField(Build.VERSION.SDK_INT >= Build.VERSION_CODES.BAKLAVA &&
                Build.VERSION.SDK_INT_FULL >= Build.VERSION_CODES_FULL.BAKLAVA_1 ? "mSecureContentPolicy" : "mCaptureSecureLayers");
        captureSecureLayersField.setAccessible(true);
        Hooker hooker = chain -> {
            var captureArgs = chain.getArg(0);
            try {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.BAKLAVA &&
                        Build.VERSION.SDK_INT_FULL >= Build.VERSION_CODES_FULL.BAKLAVA_1) {
                    captureSecureLayersField.set(captureArgs, 1);
                } else {
                    captureSecureLayersField.set(captureArgs, true);
                }
            } catch (IllegalAccessException t) {
                log(Log.ERROR, TAG, "ScreenCaptureHooker failed", t);
            }
            return chain.proceed();
        };
        hookMethods(screenCaptureClazz, hooker, "nativeCaptureDisplay");
        hookMethods(screenCaptureClazz, hooker, "nativeCaptureLayers");
    }

    private void hookDisplayControl(ClassLoader classLoader) throws ClassNotFoundException, NoSuchMethodException {
        var displayControlClazz = Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE ?
                classLoader.loadClass("com.android.server.display.DisplayControl") :
                SurfaceControl.class;
        var systemServerCl = displayControlClazz.getClassLoader();
        var method = displayControlClazz.getDeclaredMethod(
                Build.VERSION.SDK_INT >= Build.VERSION_CODES.VANILLA_ICE_CREAM ?
                        "createVirtualDisplay" :
                        "createDisplay", String.class, boolean.class);
        hookE(method).intercept(chain -> {
            if (Build.VERSION.SDK_INT < Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                var stackTrace = new Throwable().getStackTrace();
                for (var frame : stackTrace) {
                    var name = frame.getMethodName();
                    try {
                        if (name.equals("createVirtualDisplayLocked") &&
                                classLoader.loadClass(frame.getClassName()).getClassLoader() == systemServerCl) {
                            return chain.proceed();
                        }
                    } catch (ClassNotFoundException ignored) {
                    }
                }
            }
            var args = chain.getArgs().toArray();
            args[1] = true;
            return chain.proceed(args);
        });
    }

    private void hookVirtualDisplayAdapter(ClassLoader classLoader) throws ClassNotFoundException {
        var displayControlClazz = classLoader.loadClass("com.android.server.display.VirtualDisplayAdapter");
        hookMethods(displayControlClazz, chain -> {
            var caller = (int) chain.getArg(2);
            if (caller >= 10000 && chain.getArg(1) == null) {
                // not os and not media projection
                return chain.proceed();
            }
            for (int i = 3; i < chain.getArgs().size(); i++) {
                var arg = chain.getArg(i);
                if (arg instanceof Integer flags) {
                    flags |= DisplayManager.VIRTUAL_DISPLAY_FLAG_SECURE;
                    var args = chain.getArgs().toArray();
                    args[i] = flags;
                    return chain.proceed(args);
                }
            }
            log(Log.WARN, TAG, "flag not found in CreateVirtualDisplayLockedHooker");
            return chain.proceed();
        }, "createVirtualDisplayLocked");
    }

    @RequiresApi(Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    private void hookActivityTaskManagerService(ClassLoader classLoader) throws ClassNotFoundException, NoSuchMethodException {
        var activityTaskManagerServiceClazz = classLoader.loadClass("com.android.server.wm.ActivityTaskManagerService");
        var iBinderClazz = classLoader.loadClass("android.os.IBinder");
        var iScreenCaptureObserverClazz = classLoader.loadClass("android.app.IScreenCaptureObserver");
        var method = activityTaskManagerServiceClazz.getDeclaredMethod("registerScreenCaptureObserver", iBinderClazz, iScreenCaptureObserverClazz);
        hookE(method).intercept(chain -> null);
    }

    @RequiresApi(Build.VERSION_CODES.VANILLA_ICE_CREAM)
    private void hookWindowManagerService(ClassLoader classLoader) throws ClassNotFoundException, NoSuchMethodException {
        var windowManagerServiceClazz = classLoader.loadClass("com.android.server.wm.WindowManagerService");
        var iScreenRecordingCallbackClazz = classLoader.loadClass("android.window.IScreenRecordingCallback");
        var method = windowManagerServiceClazz.getDeclaredMethod("registerScreenRecordingCallback", iScreenRecordingCallbackClazz);
        hookE(method).intercept(chain -> false);
    }

    /**
     * Screenshot detection choke points inside {@code ActivityRecord} (U~Baklava).
     *
     * <p>{@code registerCaptureObserver} stores the app's {@code IScreenCaptureObserver}
     * in {@code mCaptureCallbacks}; {@code reportScreenCaptured} is the single funnel
     * every dispatch path goes through ({@code WindowManagerService#notifyScreenshotListeners}
     * and anything OEM-specific that iterates visible activities). No-op'ing both means
     * no observer is ever stored and no observer is ever notified, regardless of which
     * caller triggers a screenshot.
     */
    @RequiresApi(Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    private void hookActivityRecord(ClassLoader classLoader) throws ClassNotFoundException, NoSuchMethodException {
        var activityRecordClazz = classLoader.loadClass("com.android.server.wm.ActivityRecord");
        var iScreenCaptureObserverClazz = classLoader.loadClass("android.app.IScreenCaptureObserver");
        var register = activityRecordClazz.getDeclaredMethod("registerCaptureObserver", iScreenCaptureObserverClazz);
        hookE(register).intercept(chain -> null);
        var report = activityRecordClazz.getDeclaredMethod("reportScreenCaptured");
        hookE(report).intercept(chain -> null);
    }

    /**
     * {@code IWindowManager#notifyScreenshotListeners(int)} is invoked by SystemUI after a
     * hardware-chord screenshot; it dispatches {@code reportScreenCaptured} to every visible
     * registered activity and returns their component names for SystemUI's
     * "screenshot detected" notice. Returning an empty list skips both the dispatch
     * and the notice (SystemUI renders nothing for an empty list).
     */
    @RequiresApi(Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    private void hookNotifyScreenshotListeners(ClassLoader classLoader) throws ClassNotFoundException, NoSuchMethodException {
        var windowManagerServiceClazz = classLoader.loadClass("com.android.server.wm.WindowManagerService");
        var method = windowManagerServiceClazz.getDeclaredMethod("notifyScreenshotListeners", int.class);
        hookE(method).intercept(chain -> new ArrayList<>());
    }

    /**
     * Screen-recording detection controller (V~Baklava): {@code register} stores the app's
     * {@code IScreenRecordingCallback} (also reached when the WMS-level hook is bypassed by
     * an OEM path), and {@code dispatchCallbacks} is the single funnel for
     * on/off/visibility notifications. No-op'ing both keeps apps blind even if a callback
     * slips through registration.
     */
    @RequiresApi(Build.VERSION_CODES.VANILLA_ICE_CREAM)
    private void hookScreenRecordingCallbackController(ClassLoader classLoader) throws ClassNotFoundException {
        var controllerClazz = classLoader.loadClass("com.android.server.wm.ScreenRecordingCallbackController");
        hookMethods(controllerClazz, chain -> false, "register");
        hookMethods(controllerClazz, chain -> null, "dispatchCallbacks");
    }

    private void hookActivityManagerService(ClassLoader classLoader) throws ClassNotFoundException, NoSuchMethodException {
        var activityTaskManagerServiceClazz = classLoader.loadClass("com.android.server.am.ActivityManagerService");
        var method = activityTaskManagerServiceClazz.getDeclaredMethod("checkPermission", String.class, int.class, int.class);
        hookE(method).intercept(chain -> {
            var permission = chain.getArg(0);
            if ("android.permission.CAPTURE_BLACKOUT_CONTENT".equals(permission)) {
                var args = chain.getArgs().toArray();
                args[0] = "android.permission.READ_FRAME_BUFFER";
                return chain.proceed(args);
            }
            return chain.proceed();
        });
    }

    @RequiresApi(Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    private void hookHyperOS(ClassLoader classLoader) throws ClassNotFoundException {
        var windowManagerServiceImplClazz = classLoader.loadClass("com.android.server.wm.WindowManagerServiceImpl");
        hookMethods(windowManagerServiceImplClazz, chain -> false, "notAllowCaptureDisplay");
    }

    private void hookScreenshotHardwareBuffer(ClassLoader classLoader) throws ClassNotFoundException, NoSuchMethodException {
        Class<?> screenshotHardwareBufferClazz;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.BAKLAVA && Build.VERSION.SDK_INT_FULL >= Build.VERSION_CODES_FULL.BAKLAVA_1) {
            screenshotHardwareBufferClazz = classLoader.loadClass("android.window.ScreenCaptureInternal$ScreenshotHardwareBuffer");
        } else if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            screenshotHardwareBufferClazz = classLoader.loadClass("android.window.ScreenCapture$ScreenshotHardwareBuffer");
        } else {
            screenshotHardwareBufferClazz = classLoader.loadClass("android.view.SurfaceControl$ScreenshotHardwareBuffer");
        }
        var method = screenshotHardwareBufferClazz.getDeclaredMethod("containsSecureLayers");
        hookE(method).intercept(chain -> false);
    }

    @RequiresApi(Build.VERSION_CODES.VANILLA_ICE_CREAM)
    private void hookOplusScreenCapture(ClassLoader classLoader) throws ClassNotFoundException, NoSuchMethodException {
        var oplusScreenCaptureClazz = classLoader.loadClass("com.oplus.screenshot.OplusScreenCapture$CaptureArgs$Builder");
        var method = oplusScreenCaptureClazz.getDeclaredMethod("setUid", long.class);
        hookE(method).intercept(chain -> {
            var args = chain.getArgs().toArray();
            args[0] = -1;
            return chain.proceed(args);
        });
    }

    private void hookOplus(ClassLoader classLoader) throws ClassNotFoundException {
        // caller: com.android.server.wm.OplusLongshotWindowDump#dumpWindows
        var longshotMainClazz = classLoader.loadClass("com.android.server.wm.OplusLongshotMainWindow");
        hookMethods(longshotMainClazz, chain -> false, "hasSecure");
    }

    private void hookOneUI(ClassLoader classLoader) throws ClassNotFoundException {
        var wmScreenshotControllerClazz = classLoader.loadClass("com.android.server.wm.WmScreenshotController");
        hookMethods(wmScreenshotControllerClazz, chain -> true, "canBeScreenshotTarget");
    }

    private void hookMethods(Class<?> clazz, Hooker hooker, String... names) {
        var list = Arrays.asList(names);
        Arrays.stream(clazz.getDeclaredMethods())
                .filter(method -> list.contains(method.getName()))
                .forEach(method -> hookE(method).intercept(hooker));
    }

    private Hook.Builder hookE(Executable executable) {
        return Hook.hook(executable);
    }

    private void hookOplusHardwareBuffer(ClassLoader classLoader) throws ClassNotFoundException, NoSuchMethodException {
        var clazz = classLoader.loadClass("com.oplus.screenshot.OplusScreenCapture$ScreenshotHardwareBuffer");
        var method = clazz.getDeclaredMethod("containsSecureLayers");
        hookE(method).intercept(chain -> false);
    }

    private void hookOplusInfoMonitor(ClassLoader classLoader) throws ClassNotFoundException, NoSuchMethodException {
        var oplusInfoMonitorClazz = classLoader.loadClass("com.oplus.display.OplusInfoMonitor");
        var listenerClazz = classLoader.loadClass("com.oplus.display.OplusInfoMonitor$OplusInfoMonitorListener");
        var method = oplusInfoMonitorClazz.getDeclaredMethod("registerSfEvent", listenerClazz, int.class, String.class);
        hookE(method).intercept(chain -> {
            var listener = chain.getArg(0);
            var tag = chain.getArg(2);
            if ("com.oplus.screenrecordersecure".equals(tag)
                    && listener != null
                    && listener.getClass().getName().startsWith("com.oplus.screenrecorder.")) {
                return null;
            }
            return chain.proceed();
        });
    }

    private static void log(int priority, String tag, String message) {
        Log.println(priority, tag, message);
    }

    private static void log(int priority, String tag, String message, Throwable t) {
        Log.println(priority, tag, message + ": " + t);
        Log.println(priority, tag, Log.getStackTraceString(t));
    }
}
