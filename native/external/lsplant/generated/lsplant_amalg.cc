// LSPlant single-translation-unit amalgamation.
// Sections follow the original module dependency order.
#pragma once

#include <jni.h>
#include <lsplant_std.hpp>
#include <lsplant.hpp>
#include <logging.hpp>
#include <utils/jni_helper.hpp>
#include <utils/hook_helper.hpp>
#include <utils/type_traits.hpp>
#include <dex_builder.h>

// ====================== common.cxx ======================

#include <jni.h>
#include <parallel_hashmap/phmap.h>
#include <sys/system_properties.h>

#include "logging.hpp"



namespace lsplant {

namespace art {
class ArtMethod;
namespace mirror {
class Class;
}
namespace dex {
class ClassDef {};
}  // namespace dex

}  // namespace art

template <class K, class V, class Hash = phmap::priv::hash_default_hash<K>,
          class Eq = phmap::priv::hash_default_eq<K>,
          class Alloc = phmap::priv::Allocator<phmap::priv::Pair<const K, V>>, size_t N = 4>
using SharedHashMap = phmap::parallel_flat_hash_map<K, V, Hash, Eq, Alloc, N, std::shared_mutex>;

template <class T, class Hash = phmap::priv::hash_default_hash<T>,
          class Eq = phmap::priv::hash_default_eq<T>, class Alloc = phmap::priv::Allocator<T>,
          size_t N = 4>
using SharedHashSet = phmap::parallel_flat_hash_set<T, Hash, Eq, Alloc, N, std::shared_mutex>;

constexpr int kSdkLollipop = 21;
constexpr int kSdkLollipopMr1 = 22;
constexpr int kSdkMarshmallow = 23;
constexpr int kSdkNougat = 24;
constexpr int kSdkNougatMr1 = 25;
constexpr int kSdkOreo = 26;
constexpr int kSdkOreoMr1 = 27;
constexpr int kSdkPie = 28;
constexpr int kSdkQ = 29;
constexpr int kSdkR = 30;
constexpr int kSdkS = 31;
constexpr int kSdkSv2 = 32;
constexpr int kSdkTiramisu = 33;
constexpr int kSdkUpsideDownCake = 34;
constexpr int kSdkVanillaIceCream = 35;
constexpr int kSdkBaklava = 36;
constexpr int kSdkCinnamonBun = 37;

[[gnu::const]] inline auto GetAndroidApiLevel() {
    static auto kApiLevel = [] {
        std::array<char, PROP_VALUE_MAX> prop_value;
        __system_property_get("ro.build.version.sdk", prop_value.data());
        return std::atoi(prop_value.data());
    }();
    [[assume(kApiLevel >= __ANDROID_API__)]];
    return kApiLevel;
}

inline auto IsJavaDebuggable(JNIEnv *env) {
    static auto kDebuggable = [&env]() {
        auto sdk_int = GetAndroidApiLevel();
        if (sdk_int < kSdkPie) {
            return false;
        }
        auto runtime_class = JNI_FindClass(env, "dalvik/system/VMRuntime");
        if (!runtime_class) {
            LOGE("Failed to find VMRuntime");
            return false;
        }
        auto get_runtime_method =
            JNI_GetStaticMethodID(env, runtime_class, "getRuntime", "()Ldalvik/system/VMRuntime;");
        if (!get_runtime_method) {
            LOGE("Failed to find VMRuntime.getRuntime()");
            return false;
        }
        auto is_debuggable_method = JNI_GetMethodID(env, runtime_class, "isJavaDebuggable", "()Z");
        if (!is_debuggable_method) {
            LOGE("Failed to find VMRuntime.isJavaDebuggable()");
            return false;
        }
        auto runtime = JNI_CallStaticObjectMethod(env, runtime_class, get_runtime_method);
        if (!runtime) {
            LOGE("Failed to get VMRuntime");
            return false;
        }
        bool is_debuggable = JNI_CallBooleanMethod(env, runtime, is_debuggable_method);
        LOGD("java runtime debuggable %s", is_debuggable ? "true" : "false");
        return is_debuggable;
    }();
    return kDebuggable;
}

constexpr auto kPointerSize = sizeof(void *);

SharedHashMap<art::ArtMethod *, std::pair<jobject, art::ArtMethod *>> hooked_methods_;

SharedHashMap<const art::dex::ClassDef *, phmap::flat_hash_set<art::ArtMethod *>> hooked_classes_;

SharedHashSet<art::ArtMethod *> deoptimized_methods_set_;

SharedHashMap<const art::dex::ClassDef *, phmap::flat_hash_set<art::ArtMethod *>>
    deoptimized_classes_;

SharedHashSet<art::ArtMethod *> proxied_backup_methods_;

std::list<std::pair<art::ArtMethod *, art::ArtMethod *>> jit_movements_;
std::shared_mutex jit_movements_lock_;

inline art::ArtMethod *IsHooked(art::ArtMethod *art_method, bool including_backup = false) {
    art::ArtMethod *backup = nullptr;
    hooked_methods_.if_contains(art_method, [&backup, &including_backup](const auto &it) {
        if (including_backup || it.second.first) backup = it.second.second;
    });
    return backup;
}

inline art::ArtMethod *IsBackup(art::ArtMethod *art_method) {
    art::ArtMethod *backup = nullptr;
    hooked_methods_.if_contains(art_method, [&backup](const auto &it) {
        if (!it.second.first) backup = it.second.second;
    });
    return backup;
}

inline bool IsDeoptimized(art::ArtMethod *art_method) {
    return deoptimized_methods_set_.contains(art_method);
}

inline std::list<std::pair<art::ArtMethod *, art::ArtMethod *>> GetJitMovements() {
    std::unique_lock lk(jit_movements_lock_);
    return std::move(jit_movements_);
}

inline void RecordHooked(art::ArtMethod *target, const art::dex::ClassDef *class_def,
                         jobject reflected_backup, art::ArtMethod *backup) {
    hooked_classes_.lazy_emplace_l(
        class_def, [&target](auto &it) { it.second.emplace(target); },
        [&class_def, &target](const auto &ctor) {
            ctor(class_def, phmap::flat_hash_set<art::ArtMethod *>{target});
        });
    hooked_methods_.insert({std::make_pair(target, std::make_pair(reflected_backup, backup)),
                            std::make_pair(backup, std::make_pair(nullptr, target))});
}

inline void RecordDeoptimized(const art::dex::ClassDef *class_def, art::ArtMethod *art_method) {
    {
        deoptimized_classes_[class_def].emplace(art_method);
    }
    deoptimized_methods_set_.insert(art_method);
}

inline void RecordJitMovement(art::ArtMethod *target, art::ArtMethod *backup) {
    std::unique_lock lk(jit_movements_lock_);
    jit_movements_.emplace_back(target, backup);
}
}  // namespace lsplant

// ====================== art/runtime/art_method.cxx ======================

#include "logging.hpp"




namespace lsplant::art {

struct alignas(4) [[gnu::packed]] QuickMethodFrameInfo {
    [[maybe_unused]] uint32_t frame_size_in_bytes;
    [[maybe_unused]] uint32_t core_spill_mask;
    [[maybe_unused]] uint32_t fp_spill_mask;
};

class ArtMethod {
    inline static ArtMethod *abstract_method_{};

    inline static auto SetNotIntrinsic_ =
        "_ZN3art9ArtMethod15SetNotIntrinsicEv"_sym.as<void (ArtMethod::*)()>;

    inline static auto PrettyMethod_ =
            "_ZN3art9ArtMethod12PrettyMethodEPS0_b"_sym.as<std::string(ArtMethod::*)(bool)>;

    inline static auto PrettyMethodStatic_ =
            "_ZN3art12PrettyMethodEPNS_9ArtMethodEb"_sym.as<std::string(ArtMethod *thiz, bool with_signature)>;

    inline static auto PrettyMethodMirror_ =
            "_ZN3art12PrettyMethodEPNS_6mirror9ArtMethodEb"_sym.as<std::string(ArtMethod *thiz, bool with_signature)>;

    inline static auto GetMethodShortyL_ =
            "_ZN3artL15GetMethodShortyEP7_JNIEnvP10_jmethodID"_sym.as<const char *(JNIEnv *env, jmethodID method)>;

    inline static auto GetMethodShorty_ =
            "_ZN3art15GetMethodShortyEP7_JNIEnvP10_jmethodID"_sym.as<const char *(JNIEnv *env, jmethodID mid)>;

    inline static auto ThrowInvocationTimeError_ =
            "_ZN3art9ArtMethod24ThrowInvocationTimeErrorEv"_sym.as<void(ArtMethod::*)()>;

    inline static auto art_interpreter_to_compiled_code_bridge_ =
            "artInterpreterToCompiledCodeBridge"_sym.as<void()>;

    inline static auto GetQuickFrameInfo_ =
        "_ZN3art9ArtMethod17GetQuickFrameInfoEv"_sym.hook->*
        []<MemBackup auto backup>(ArtMethod *thiz) static -> QuickMethodFrameInfo {
        if (proxied_backup_methods_.contains(thiz)) [[unlikely]] {
            return backup(abstract_method_);
        }
        return backup(thiz);
    };

    inline void ThrowInvocationTimeError() {
        if (ThrowInvocationTimeError_) {
            [[likely]] ThrowInvocationTimeError_(this);
        }
    }

public:
    inline static const char *GetMethodShorty(JNIEnv *env, jobject method) {
        if (GetMethodShortyL_) {
            return GetMethodShortyL_(env, env->FromReflectedMethod(method));
        }
        return GetMethodShorty_(env, env->FromReflectedMethod(method));
    }

    void SetNonCompilable() {
        auto access_flags = GetAccessFlags();
        access_flags |= kAccCompileDontBother;
        access_flags &= ~kAccPreCompiled;
        SetAccessFlags(access_flags);
    }

    void ClearFastInterpretFlag() {
        auto access_flags = GetAccessFlags();
        access_flags &= ~kAccFastInterpreterToInterpreterInvoke;
        SetAccessFlags(access_flags);
    }

    void SetPrivate() {
        auto access_flags = GetAccessFlags();
        access_flags |= kAccPrivate;
        access_flags &= ~kAccProtected;
        access_flags &= ~kAccPublic;
        SetAccessFlags(access_flags);
    }

    void SetPublic() {
        auto access_flags = GetAccessFlags();
        access_flags |= kAccPublic;
        access_flags &= ~kAccProtected;
        access_flags &= ~kAccPrivate;
        SetAccessFlags(access_flags);
    }

    void SetProtected() {
        auto access_flags = GetAccessFlags();
        access_flags |= kAccProtected;
        access_flags &= ~kAccPrivate;
        access_flags &= ~kAccPublic;
        SetAccessFlags(access_flags);
    }

    void SetNonFinal() {
        auto access_flags = GetAccessFlags();
        access_flags &= ~kAccFinal;
        SetAccessFlags(access_flags);
    }

    void SetNative() {
        auto access_flags = GetAccessFlags();
        access_flags |= kAccNative;
        SetAccessFlags(access_flags);
    }

    void SetNonNative() {
        auto access_flags = GetAccessFlags();
        access_flags &= ~kAccNative;
        SetAccessFlags(access_flags);
    }

    void SetNonIntrinsic() {
        if (SetNotIntrinsic_) [[likely]] {
            SetNotIntrinsic_(this);
        } else if (kAccIntrinsic) [[likely]] {
            auto access_flags = GetAccessFlags();
            access_flags &= ~kAccIntrinsic;
            SetAccessFlags(access_flags);
        }
    }

    bool IsPrivate() { return GetAccessFlags() & kAccPrivate; }
    bool IsProtected() { return GetAccessFlags() & kAccProtected; }
    bool IsPublic() { return GetAccessFlags() & kAccPublic; }
    bool IsFinal() { return GetAccessFlags() & kAccFinal; }
    bool IsStatic() { return GetAccessFlags() & kAccStatic; }
    bool IsNative() { return GetAccessFlags() & kAccNative; }
    bool IsAbstract() { return GetAccessFlags() & kAccAbstract; }
    bool IsConstructor() { return GetAccessFlags() & kAccConstructor; }

    void CopyFrom(const ArtMethod *other) { std::memcpy(this, other, art_method_size); }

    void SetEntryPoint(void *entry_point) {
        *reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(this) + entry_point_offset) =
            entry_point;
        if (interpreter_entry_point_offset) [[unlikely]] {
            *reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(this) +
                                       interpreter_entry_point_offset) =
                reinterpret_cast<void *>(&art_interpreter_to_compiled_code_bridge_);
        }
    }

    void *GetEntryPoint() {
        return *reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(this) + entry_point_offset);
    }

    void *GetData() {
        return *reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(this) + data_offset);
    }

    void SetData(void *data) {
        *reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(this) + data_offset) = data;
    }

    uint32_t GetAccessFlags() {
        return (reinterpret_cast<const std::atomic<uint32_t> *>(reinterpret_cast<uintptr_t>(this) +
                                                                access_flags_offset))
            ->load(std::memory_order_relaxed);
    }

    void SetAccessFlags(uint32_t flags) {
        return (reinterpret_cast<std::atomic<uint32_t> *>(reinterpret_cast<uintptr_t>(this) +
                                                          access_flags_offset))
            ->store(flags, std::memory_order_relaxed);
    }

    std::string PrettyMethod(bool with_signature = true) {
        if (PrettyMethod_) [[likely]]
            return PrettyMethod_(this, with_signature);
        if (PrettyMethodStatic_) return PrettyMethodStatic_(this, with_signature);
        if (PrettyMethodMirror_) return PrettyMethodMirror_(this, with_signature);
        return "null sym";
    }

    mirror::Class *GetDeclaringClass() {
        return reinterpret_cast<mirror::Class *>(*reinterpret_cast<uint32_t *>(
            reinterpret_cast<uintptr_t>(this) + declaring_class_offset));
    }

    std::unique_ptr<ArtMethod> Clone() {
        auto *method = reinterpret_cast<ArtMethod*>(::operator new(art_method_size));
        method->CopyFrom(this);
        return std::unique_ptr<ArtMethod>(method);
    }

    void BackupTo(ArtMethod *backup) {
        SetNonCompilable();

        // copy after setNonCompilable
        backup->CopyFrom(this);

        ClearFastInterpretFlag();

        if (!backup->IsStatic()) backup->SetPrivate();
    }

    static art::ArtMethod *FromReflectedMethod(JNIEnv *env, jobject method) {
        if (art_method_field) [[likely]] {
            return reinterpret_cast<art::ArtMethod *>(
                JNI_GetLongField(env, method, art_method_field));
        } else {
            return reinterpret_cast<art::ArtMethod *>(env->FromReflectedMethod(method));
        }
    }

    static bool Init(JNIEnv *env, const HookHandler handler) {
        auto sdk_int = GetAndroidApiLevel();
        ScopedLocalRef<jclass> executable{env, nullptr};
        if (sdk_int >= kSdkOreo) {
            executable = JNI_FindClass(env, "java/lang/reflect/Executable");
        } else if (sdk_int >= kSdkMarshmallow) {
            executable = JNI_FindClass(env, "java/lang/reflect/AbstractMethod");
        } else {
            executable = JNI_FindClass(env, "java/lang/reflect/ArtMethod");
        }
        if (!executable) {
            LOGE("Failed to find Executable/AbstractMethod/ArtMethod");
            return false;
        }

        if (sdk_int >= kSdkMarshmallow) [[likely]] {
            if (art_method_field = JNI_GetFieldID(env, executable, "artMethod", "J");
                !art_method_field) {
                LOGE("Failed to find artMethod field");
                return false;
            }
        }

        auto throwable = JNI_FindClass(env, "java/lang/Throwable");
        if (!throwable) {
            LOGE("Failed to find Throwable");
            return false;
        }
        auto clazz = JNI_FindClass(env, "java/lang/Class");
        static_assert(std::is_same_v<decltype(clazz)::BaseType, jclass>);
        jmethodID get_declared_constructors = JNI_GetMethodID(env, clazz, "getDeclaredConstructors",
                                                              "()[Ljava/lang/reflect/Constructor;");
        const auto constructors =
            JNI_Cast<jobjectArray>(JNI_CallObjectMethod(env, throwable, get_declared_constructors));
        if (constructors.size() < 2) {
            LOGE("Throwable has less than 2 constructors");
            return false;
        }
        auto first_ctor = constructors[0];
        auto second_ctor = constructors[1];
        auto *first = FromReflectedMethod(env, first_ctor.get());
        auto *second = FromReflectedMethod(env, second_ctor.get());
        art_method_size = reinterpret_cast<uintptr_t>(second) - reinterpret_cast<uintptr_t>(first);
        LOGD("ArtMethod size: %zu", art_method_size);

        if (__builtin_align_up(4 * 9, kPointerSize) + kPointerSize * 3 < art_method_size) [[unlikely]] {
            if (sdk_int >= kSdkMarshmallow) {
                LOGW("ArtMethod size exceeds maximum assume. There may be something wrong.");
            }
        }

        entry_point_offset = art_method_size - kPointerSize;
        data_offset = entry_point_offset - kPointerSize;

        if (sdk_int >= kSdkMarshmallow) [[likely]] {
            if (auto access_flags_field = JNI_GetFieldID(env, executable, "accessFlags", "I");
                access_flags_field) {
                uint32_t real_flags = JNI_GetIntField(env, first_ctor, access_flags_field);
                for (size_t i = 0; i < art_method_size; i += sizeof(uint32_t)) {
                    if (*reinterpret_cast<uint32_t *>(reinterpret_cast<uintptr_t>(first) + i) ==
                        real_flags) {
                        access_flags_offset = i;
                        break;
                    }
                }
            }
            if (access_flags_offset == 0) {
                LOGW("Failed to find accessFlags field. Fallback to 4.");
                access_flags_offset = 4U;
            }
        } else {
            auto art_field = JNI_FindClass(env, "java/lang/reflect/ArtField");
            auto field = JNI_FindClass(env, "java/lang/reflect/Field");
            auto art_field_field =
                JNI_GetFieldID(env, field, "artField", "Ljava/lang/reflect/ArtField;");
            auto field_offset = JNI_GetFieldID(env, art_field, "offset", "I");
            auto get_offset_from_art_method = [&](const char *name, const char *sig) {
                return JNI_GetIntField(
                    env,
                    JNI_GetObjectField(
                        env,
                        JNI_ToReflectedField(env, executable,
                                             JNI_GetFieldID(env, executable, name, sig), false),
                        art_field_field),
                    field_offset);
            };
            access_flags_offset = get_offset_from_art_method("accessFlags", "I");
            declaring_class_offset =
                get_offset_from_art_method("declaringClass", "Ljava/lang/Class;");
            if (sdk_int == kSdkLollipop) {
                entry_point_offset =
                    get_offset_from_art_method("entryPointFromQuickCompiledCode", "J");
                interpreter_entry_point_offset =
                    get_offset_from_art_method("entryPointFromInterpreter", "J");
                data_offset = get_offset_from_art_method("entryPointFromJni", "J");
            }
        }
        LOGD("ArtMethod::declaring_class offset: %zu", declaring_class_offset);
        LOGD("ArtMethod::entrypoint offset: %zu", entry_point_offset);
        LOGD("ArtMethod::data offset: %zu", data_offset);
        LOGD("ArtMethod::access_flags offset: %zu", access_flags_offset);

        if (sdk_int < kSdkR) {
            kAccPreCompiled = 0;
        } else if (sdk_int >= kSdkS) {
            kAccPreCompiled = 0x00800000;
        }
        if (sdk_int < kSdkQ) kAccFastInterpreterToInterpreterInvoke = 0;
        if (sdk_int < kSdkOreo) kAccIntrinsic = 0;

        if (sdk_int >= kSdkPie && !handler(SetNotIntrinsic_)) {
            LOGW("Failed to find SetNotIntrinsic, use hard-coded kAccIntrinsic instead");
        }

        if (!handler(GetMethodShortyL_, true, GetMethodShorty_)) {
            LOGE("Failed to find GetMethodShorty");
            return false;
        }

        handler(PrettyMethod_, PrettyMethodStatic_, PrettyMethodMirror_);

        if (sdk_int <= kSdkOreo) [[unlikely]] {
            auto abstract_method_error = JNI_FindClass(env, "java/lang/AbstractMethodError");
            if (!abstract_method_error) {
                LOGE("Failed to find AbstractMethodError");
                return false;
            }
            if (sdk_int == kSdkOreo) [[unlikely]] {
                auto executable_get_name =
                    JNI_GetMethodID(env, executable, "getName", "()Ljava/lang/String;");
                if (!executable_get_name) {
                    LOGE("Failed to find Executable.getName");
                    return false;
                }
                handler(ThrowInvocationTimeError_);
                auto abstract_method = FromReflectedMethod(
                    env, JNI_ToReflectedMethod(env, executable, executable_get_name, false).get());
                uint32_t access_flags = abstract_method->GetAccessFlags();
                abstract_method->SetAccessFlags(access_flags | kAccDefaultConflict);
                abstract_method->ThrowInvocationTimeError();
                abstract_method->SetAccessFlags(access_flags);
            }
            if (auto exception = env->ExceptionOccurred();
                env->ExceptionClear(),
                (!exception || JNI_IsInstanceOf(env, exception, abstract_method_error)))
                [[likely]] {
                kAccCompileDontBother = kAccDefaultConflict;
            }
        }
        if (sdk_int == kSdkMarshmallow) [[unlikely]] {
            auto executable_get_name =
                JNI_GetMethodID(env, executable, "getName", "()Ljava/lang/String;");
            if (!executable_get_name) {
                LOGE("Failed to find Executable.getName");
                return false;
            }
            abstract_method_ = FromReflectedMethod(
                env, JNI_ToReflectedMethod(env, executable, executable_get_name, false).get());
            if (!abstract_method_ || !abstract_method_->IsAbstract()) [[unlikely]] {
                LOGW("Abstract method Executable.getName not found");
            }
        }
        if (sdk_int < kSdkNougat) {
            kAccCompileDontBother = 0;
        }
        if (sdk_int <= kSdkMarshmallow) [[unlikely]] {
            if (!handler(art_interpreter_to_compiled_code_bridge_)) {
                return false;
            }
            if (sdk_int >= kSdkLollipopMr1) {
                interpreter_entry_point_offset = entry_point_offset - 2 * kPointerSize;
            }
        }

        return true;
    }

    static void InitHooks(const HookHandler &handler) {
        if (GetAndroidApiLevel() == kSdkMarshmallow && abstract_method_ &&
            abstract_method_->IsAbstract() && !handler(GetQuickFrameInfo_)) [[unlikely]] {
            LOGW("Failed to hook GetQuickFrameInfo, hooking proxy method may crash");
        }
    }

    static size_t GetEntryPointOffset() { return entry_point_offset; }

    constexpr static uint32_t kAccPublic = 0x0001;           // class, field, method, ic
    constexpr static uint32_t kAccPrivate = 0x0002;          // field, method, ic
    constexpr static uint32_t kAccProtected = 0x0004;        // field, method, ic
    constexpr static uint32_t kAccStatic = 0x0008;           // field, method, ic
    constexpr static uint32_t kAccNative = 0x0100;           // method
    constexpr static uint32_t kAccFinal = 0x0010;            // class, field, method, ic
    constexpr static uint32_t kAccAbstract = 0x0400;         // class, method, ic
    constexpr static uint32_t kAccConstructor = 0x00010000;  // method (dex only) <(cl)init>

private:
    inline static jfieldID art_method_field = nullptr;
    inline static size_t art_method_size = 0;
    inline static size_t entry_point_offset = 0;
    inline static size_t interpreter_entry_point_offset = 0;
    inline static size_t data_offset = 0;
    inline static size_t access_flags_offset = 0;
    inline static size_t declaring_class_offset = 0;
    inline static uint32_t kAccFastInterpreterToInterpreterInvoke = 0x40000000;
    inline static uint32_t kAccPreCompiled = 0x00200000;
    inline static uint32_t kAccCompileDontBother = 0x02000000;
    inline static uint32_t kAccDefaultConflict = 0x01000000;
    inline static uint32_t kAccIntrinsic = 0x80000000;
};

}  // namespace lsplant::art

// ====================== art/runtime/thread.cxx ======================




namespace lsplant::art {
class Thread {
    inline static auto CurrentFromGdb_ = "_ZN3art6Thread14CurrentFromGdbEv"_sym.as<Thread *()>;

public:
    static Thread *Current() {
        if (CurrentFromGdb_) [[likely]]
            return CurrentFromGdb_();
        return nullptr;
    }

    static bool Init(const HookHandler &handler) {
        if (!handler(CurrentFromGdb_)) [[unlikely]] {
            return false;
        }
        return true;
    }
};
}  // namespace lsplant::art

// ====================== art/runtime/handle.cxx ======================



namespace lsplant::art {

    template <typename MirrorType>
    class ObjPtr {
    public:
        inline MirrorType *operator->() const { return Ptr(); }

        inline MirrorType *Ptr() const { return reference_; }

        inline operator MirrorType *() const { return Ptr(); }

    private:
        MirrorType *reference_;
    };

    template <bool kPoisonReferences, class MirrorType>
    class alignas(4) [[gnu::packed]] ObjectReference {
        static MirrorType *Decompress(std::uint32_t ref) {
            std::uintptr_t as_bits = kPoisonReferences ? -ref : ref;
            return reinterpret_cast<MirrorType *>(as_bits);
        }

        std::uint32_t reference_;

    public:
        MirrorType *AsMirrorPtr() const { return Decompress(reference_); }
    };

    template <class MirrorType>
    class alignas(4) [[gnu::packed]] CompressedReference
        : public ObjectReference<false, MirrorType> {};

    template <class MirrorType>
    class alignas(4) [[gnu::packed]] StackReference : public CompressedReference<MirrorType> {};

    template <typename To, typename From>  // use like this: down_cast<T*>(foo);
    inline To down_cast(From * f) {        // so we only accept pointers
        static_assert(std::is_base_of_v<From, std::remove_pointer_t<To>>,
                      "down_cast unsafe as To is not a subtype of From");

        return static_cast<To>(f);
    }

    class ValueObject {};

    template <class ReflectiveType>
    class ReflectiveReference {
    public:
        static_assert(std::is_same_v<ReflectiveType, ArtMethod>, "Unknown type!");

        ReflectiveType *Ptr() { return val_; }

        void Assign(ReflectiveType *r) { val_ = r; }

    private:
        ReflectiveType *val_;
    };

    template <typename T>
    class ReflectiveHandle : public ValueObject {
    public:
        static_assert(std::is_same_v<T, ArtMethod>, "Expected ArtField or ArtMethod");

        T *Get() { return reference_->Ptr(); }

        void Set(T *val) { reference_->Assign(val); }

    protected:
        ReflectiveReference<T> *reference_;
    };

    template <typename T>
    class Handle : public ValueObject {
    public:
        Handle(const Handle<T> &handle) : reference_(handle.reference_) {}

        Handle<T> &operator=(const Handle<T> &handle) {
            reference_ = handle.reference_;
            return *this;
        }
        //    static_assert(std::is_same_v<T, mirror::Class>, "Expected mirror::Class");

        auto operator->() { return Get(); }

        T *Get() { return down_cast<T *>(reference_->AsMirrorPtr()); }

    protected:
        StackReference<T> *reference_;
    };

    // static_assert(!std::is_trivially_copyable_v<Handle<mirror::Class>>);

    // https://cs.android.com/android/_/android/platform/art/+/38cea84b362a10859580e788e984324f36272817
    template <typename T>
    class TrivialHandle : public ValueObject {
    public:
        //    static_assert(std::is_same_v<T, mirror::Class>, "Expected mirror::Class");

        auto operator->() { return Get(); }

        T *Get() { return down_cast<T *>(reference_->AsMirrorPtr()); }

    protected:
        StackReference<T> *reference_;
    };
}  // namespace lsplant::art

// ====================== art/mirror/class.cxx ======================

#include <parallel_hashmap/phmap.h>

#include "logging.hpp"




namespace lsplant::art::mirror {

class Class {
private:
    inline static auto GetClassDef_ =
            "_ZN3art6mirror5Class11GetClassDefEv"_sym.as<const dex::ClassDef *(Class::*)()>;

    using BackupMethods = phmap::flat_hash_map<art::ArtMethod *, void *>;
    inline static phmap::flat_hash_map<const art::Thread *,
                                       phmap::flat_hash_map<const dex::ClassDef *, BackupMethods>>
        backup_methods_;
    inline static std::mutex backup_methods_lock_;

    inline static uint8_t initialized_status = 0;

    static void BackupClassMethods(const dex::ClassDef *class_def, art::Thread *self) {
        BackupMethods out;
        if (!class_def) return;
        {
            hooked_classes_.if_contains(class_def, [&out](const auto &it) {
                for (auto method : it.second) {
                    if (method->IsStatic()) {
                        LOGV("Backup hooked method %p because of initialization", method);
                        out.emplace(method, method->GetEntryPoint());
                    }
                }
            });
        }
        {
            deoptimized_classes_.if_contains(class_def, [&out](const auto &it) {
                for (auto method : it.second) {
                    if (method->IsStatic()) {
                        LOGV("Backup deoptimized method %p because of initialization", method);
                        out.emplace(method, method->GetEntryPoint());
                    }
                }
            });
        }
        if (!out.empty()) [[unlikely]] {
            std::unique_lock lk(backup_methods_lock_);
            backup_methods_[self].emplace(class_def, std::move(out));
        }
    }

    inline static auto SetClassStatus_ =
            "_ZN3art6mirror5Class9SetStatusENS_6HandleIS1_EENS_11ClassStatusEPNS_6ThreadE"_sym.hook->*[]
        <Backup auto backup>
        (TrivialHandle<Class> h, uint8_t new_status, Thread *self) static -> void {
            if (new_status == initialized_status) {
                BackupClassMethods(GetClassDef_(h.Get()), self);
            }
            return backup(h, new_status, self);
        };

    inline static auto SetStatus_ =
        "_ZN3art6mirror5Class9SetStatusENS_6HandleIS1_EENS1_6StatusEPNS_6ThreadE"_sym.hook->*[]
        <Backup auto backup>
         (Handle<Class> h, int new_status, Thread *self) static -> void {
            if (new_status == static_cast<int>(initialized_status)) {
                BackupClassMethods(GetClassDef_(h.Get()), self);
            }
            return backup(h, new_status, self);
        };

    inline static auto TrivialSetStatus_ =
        "_ZN3art6mirror5Class9SetStatusENS_6HandleIS1_EENS1_6StatusEPNS_6ThreadE"_sym.hook->*[]
        <Backup auto backup>
        (TrivialHandle<Class> h, uint32_t new_status, Thread *self) static -> void {
            if (new_status == initialized_status) {
                BackupClassMethods(GetClassDef_(h.Get()), self);
            }
            return backup(h, new_status, self);
        };

    inline static auto ClassSetStatus_ =
        "_ZN3art6mirror5Class9SetStatusENS1_6StatusEPNS_6ThreadE"_sym.hook->*[]
        <MemBackup auto backup>
        (Class *thiz, int new_status, Thread *self) static -> void {
            if (new_status == static_cast<int>(initialized_status)) {
                BackupClassMethods(GetClassDef_(thiz), self);
            }
            return backup(thiz, new_status, self);
        };

public:
    static bool Init(const HookHandler &handler) {
        if (!handler(GetClassDef_)) {
            return false;
        }

        int sdk_int = GetAndroidApiLevel();

        if (sdk_int < kSdkOreo) {
            if (!handler(SetStatus_, ClassSetStatus_)) {
                return false;
            }
        } else {
            if (!handler(SetClassStatus_, TrivialSetStatus_)) {
                return false;
            }
        }

        if (sdk_int >= kSdkR) {
            initialized_status = 15;
        } else if (sdk_int >= kSdkPie) {
            initialized_status = 14;
        } else if (sdk_int == kSdkOreoMr1) {
            initialized_status = 11;
        } else {
            initialized_status = 10;
        }

        return true;
    }

    const dex::ClassDef *GetClassDef() { return GetClassDef_(this); }

    static auto PopBackup(const dex::ClassDef *class_def, art::Thread *self) {
        BackupMethods methods;
        if (!backup_methods_.size()) [[likely]] {
            return methods;
        }
        if (class_def) {
            std::unique_lock lk(backup_methods_lock_);
            for (auto it = backup_methods_.begin(); it != backup_methods_.end();) {
                if (auto found = it->second.find(class_def); found != it->second.end()) {
                    methods.merge(std::move(found->second));
                    it->second.erase(found);
                }
                if (it->second.empty()) {
                    backup_methods_.erase(it++);
                } else {
                    it++;
                }
            }
        } else if (self) {
            std::unique_lock lk(backup_methods_lock_);
            if (auto found = backup_methods_.find(self); found != backup_methods_.end()) {
                for (auto it = found->second.begin(); it != found->second.end();) {
                    methods.merge(std::move(it->second));
                    found->second.erase(it++);
                }
                backup_methods_.erase(found);
            }
        }
        return methods;
    }
};

}  // namespace lsplant::art::mirror

// ====================== art/runtime/runtime.cxx ======================

#include "logging.hpp"




namespace lsplant::art {

class Runtime {
public:
    enum class RuntimeDebugState {
        // This doesn't support any debug features / method tracing. This is the expected state
        // usually.
        kNonJavaDebuggable,
        // This supports method tracing and a restricted set of debug features (for ex: redefinition
        // isn't supported). We transition to this state when method tracing has started or when the
        // debugger was attached and transition back to NonDebuggable once the tracing has stopped /
        // the debugger agent has detached..
        kJavaDebuggable,
        // The runtime was started as a debuggable runtime. This allows us to support the extended
        // set
        // of debug features (for ex: redefinition). We never transition out of this state.
        kJavaDebuggableAtInit
    };

private:
    inline static auto instance_ = "_ZN3art7Runtime9instance_E"_sym.as<Runtime *>;

    inline static auto SetJavaDebuggable_ =
            "_ZN3art7Runtime17SetJavaDebuggableEb"_sym.as<void (Runtime::*)(bool)>;

    inline static auto SetRuntimeDebugState_ =
            "_ZN3art7Runtime20SetRuntimeDebugStateENS0_17RuntimeDebugStateE"_sym.as<void (Runtime::*)(RuntimeDebugState)>;

    inline static size_t debug_state_offset = 0U;

public:
    inline static Runtime *Current() { return *instance_; }

    void SetJavaDebuggable(RuntimeDebugState value) {
        if (SetJavaDebuggable_) {
            SetJavaDebuggable_(this, value != RuntimeDebugState::kNonJavaDebuggable);
        } else if (debug_state_offset > 0) {
            *reinterpret_cast<RuntimeDebugState *>(reinterpret_cast<uintptr_t>(*instance_) +
                                                   debug_state_offset) = value;
        }
    }

    static bool Init(const HookHandler &handler) {
        int sdk_int = GetAndroidApiLevel();
        if (!handler(instance_) || !*instance_) {
            return false;
        }
        LOGD("runtime instance = %p", *instance_);
        if (sdk_int >= kSdkOreo) {
            if (!handler(SetJavaDebuggable_, SetRuntimeDebugState_)) {
                return false;
            }
        }
        if (SetRuntimeDebugState_) {
            static constexpr size_t kLargeEnoughSizeForRuntime = 4096;
            std::array<uint8_t, kLargeEnoughSizeForRuntime> code;
            static_assert(static_cast<int>(RuntimeDebugState::kJavaDebuggable) != 0);
            static_assert(static_cast<int>(RuntimeDebugState::kJavaDebuggableAtInit) != 0);
            code.fill(uint8_t{0});
            auto *const fake_runtime = reinterpret_cast<Runtime *>(code.data());
            SetRuntimeDebugState_(fake_runtime, RuntimeDebugState::kJavaDebuggable);
            for (size_t i = 0; i < kLargeEnoughSizeForRuntime; ++i) {
                if (*reinterpret_cast<RuntimeDebugState *>(
                        reinterpret_cast<uintptr_t>(fake_runtime) + i) ==
                    RuntimeDebugState::kJavaDebuggable) {
                    LOGD("found debug_state at offset %zu", i);
                    debug_state_offset = i;
                    break;
                }
            }
            if (debug_state_offset == 0) {
                LOGE("failed to find debug_state");
                return false;
            }
        }
        return true;
    }
};

struct JavaDebuggableGuard {
    JavaDebuggableGuard() {
        while (true) {
            size_t expected = 0;
            if (count.compare_exchange_strong(expected, 1, std::memory_order_acq_rel,
                                              std::memory_order_acquire)) {
                Runtime::Current()->SetJavaDebuggable(
                        Runtime::RuntimeDebugState::kJavaDebuggableAtInit);
                count.fetch_add(1, std::memory_order_release);
                count.notify_all();
                break;
            }
            if (expected == 1) {
                count.wait(expected, std::memory_order_acquire);
                continue;
            }
            if (count.compare_exchange_strong(expected, expected + 1, std::memory_order_acq_rel,
                                              std::memory_order_relaxed)) {
                break;
            }
        }
    }

    ~JavaDebuggableGuard() {
        while (true) {
            size_t expected = 2;
            if (count.compare_exchange_strong(expected, 1, std::memory_order_acq_rel,
                                              std::memory_order_acquire)) {
                Runtime::Current()->SetJavaDebuggable(
                        Runtime::RuntimeDebugState::kNonJavaDebuggable);
                count.fetch_sub(1, std::memory_order_release);
                count.notify_all();
                break;
            }
            if (expected == 1) {
                count.wait(expected, std::memory_order_acquire);
                continue;
            }
            if (count.compare_exchange_strong(expected, expected - 1, std::memory_order_acq_rel,
                                              std::memory_order_relaxed)) {
                break;
            }
        }
    }

private:
    inline static std::atomic_size_t count{0};
    static_assert(std::atomic_size_t::is_always_lock_free, "Unsupported architecture");
    static_assert(std::is_same_v<std::atomic_size_t::value_type, size_t>,
                  "Unsupported architecture");
};
}  // namespace lsplant::art

// ====================== art/runtime/instrumentation.cxx ======================

#include "logging.hpp"




namespace lsplant::art {

class Instrumentation {
    inline static ArtMethod *MaybeUseBackupMethod(ArtMethod *art_method, const void *quick_code) {
        if (auto backup = IsHooked(art_method); backup && art_method->GetEntryPoint() != quick_code)
            [[unlikely]] {
            LOGD("Propagate update method code %p for hooked method %p to its backup", quick_code,
                 art_method);
            return backup;
        }
        return art_method;
    }

    inline static auto UpdateMethodsCodeToInterpreterEntryPoint_ =
        "_ZN3art15instrumentation15Instrumentation40UpdateMethodsCodeToInterpreterEntryPointEPNS_9ArtMethodE"_sym.hook->*[]
        <MemBackup auto backup>
        (Instrumentation *thiz, ArtMethod *art_method) static -> void {
            if (IsDeoptimized(art_method)) {
                LOGV("skip update entrypoint on deoptimized method %s",
                     art_method->PrettyMethod(true).c_str());
                return;
            }
            backup(thiz, MaybeUseBackupMethod(art_method, nullptr));
        };

    inline static auto InitializeMethodsCode_ =
        "_ZN3art15instrumentation15Instrumentation21InitializeMethodsCodeEPNS_9ArtMethodEPKv"_sym.hook->*[]
         <MemBackup auto backup>
         (Instrumentation *thiz, ArtMethod *art_method, const void *quick_code) static -> void {
            if (IsDeoptimized(art_method)) {
                LOGV("skip update entrypoint on deoptimized method %s",
                     art_method->PrettyMethod(true).c_str());
                return;
            }
            backup(thiz, MaybeUseBackupMethod(art_method, quick_code), quick_code);
        };

    inline static auto ReinitializeMethodsCode_ =
        "_ZN3art15instrumentation15Instrumentation23ReinitializeMethodsCodeEPNS_9ArtMethodE"_sym.hook->*[]
         <MemBackup auto backup>
         (Instrumentation *thiz, ArtMethod *art_method) static -> void {
            if (IsDeoptimized(art_method)) {
                LOGV("skip update entrypoint on deoptimized method %s",
                     art_method->PrettyMethod(true).c_str());
                return;
            }
            backup(thiz, MaybeUseBackupMethod(art_method, nullptr));
        };

public:
    static bool Init(bool java_debuggable, const HookHandler &handler) {
        if (!java_debuggable) [[likely]] {
            return true;
        }
        int sdk_int = GetAndroidApiLevel();
        if (sdk_int >= kSdkPie) [[likely]] {
            if (!handler(ReinitializeMethodsCode_, InitializeMethodsCode_, UpdateMethodsCodeToInterpreterEntryPoint_)) {
                return false;
            }
        }
        return true;
    }
};

}  // namespace lsplant::art

// ====================== art/runtime/dex_file.cxx ======================

#include "logging.hpp"




namespace lsplant::art {
class DexFile {
    struct Header {
        [[maybe_unused]] uint8_t magic_[8];
        uint32_t checksum_;  // See also location_checksum_
    };

    inline static auto OpenMemory_ =
        ("_ZN3art7DexFile10OpenMemoryEPKhjRKNSt3__112basic_stringIcNS3_11char_traitsIcEENS3_9allocatorIcEEEEjPNS_6MemMapEPKNS_10OatDexFileEPS9_"_sym |
         "_ZN3art7DexFile10OpenMemoryEPKhmRKNSt3__112basic_stringIcNS3_11char_traitsIcEENS3_9allocatorIcEEEEjPNS_6MemMapEPKNS_10OatDexFileEPS9_"_sym).as<
        std::unique_ptr<DexFile>(const uint8_t* dex_file, size_t size, const std::string& location,
                                 uint32_t location_checksum, void* mem_map,
                                 const void* oat_dex_file, std::string* error_msg)>;

    inline static auto OpenMemoryRaw_ =
        ("_ZN3art7DexFile10OpenMemoryEPKhjRKNSt3__112basic_stringIcNS3_11char_traitsIcEENS3_9allocatorIcEEEEjPNS_6MemMapEPKNS_7OatFileEPS9_"_sym |
         "_ZN3art7DexFile10OpenMemoryEPKhmRKNSt3__112basic_stringIcNS3_11char_traitsIcEENS3_9allocatorIcEEEEjPNS_6MemMapEPKNS_7OatFileEPS9_"_sym).as<
        const DexFile*(const uint8_t* dex_file, size_t size, const std::string& location,
                       uint32_t location_checksum, void* mem_map, const void* oat_dex_file,
                       std::string* error_msg)>;

    inline static auto OpenMemoryWithoutOdex_ =
            ("_ZN3art7DexFile10OpenMemoryEPKhjRKNSt3__112basic_stringIcNS3_11char_traitsIcEENS3_9allocatorIcEEEEjPNS_6MemMapEPS9_"_sym |
         "_ZN3art7DexFile10OpenMemoryEPKhmRKNSt3__112basic_stringIcNS3_11char_traitsIcEENS3_9allocatorIcEEEEjPNS_6MemMapEPS9_"_sym).as<
        const DexFile*(const uint8_t* dex_file, size_t size, const std::string& location,
                       uint32_t location_checksum, void* mem_map, std::string* error_msg)>;

    inline static auto DexFile_setTrusted_ =
            "_ZN3artL18DexFile_setTrustedEP7_JNIEnvP7_jclassP8_jobject"_sym.as<void(JNIEnv* env, jclass clazz, jobject j_cookie)>;

public:
    static const DexFile* OpenMemory(const uint8_t* dex_file, size_t size, std::string location,
                                     std::string* error_msg) {
        if (OpenMemory_) [[likely]] {
            return OpenMemory_(dex_file, size, location,
                               reinterpret_cast<const Header*>(dex_file)->checksum_, nullptr,
                               nullptr, error_msg)
                .release();
        }
        if (OpenMemoryRaw_) [[likely]] {
            return OpenMemoryRaw_(dex_file, size, location,
                                  reinterpret_cast<const Header*>(dex_file)->checksum_, nullptr,
                                  nullptr, error_msg);
        }
        if (OpenMemoryWithoutOdex_) [[likely]] {
            return OpenMemoryWithoutOdex_(dex_file, size, location,
                                          reinterpret_cast<const Header*>(dex_file)->checksum_,
                                          nullptr, error_msg);
        }
        if (error_msg) *error_msg = "null sym";
        return nullptr;
    }

    jobject ToJavaDexFile(JNIEnv* env) const {
        auto* java_dex_file = env->AllocObject(dex_file_class);
        if (!java_dex_file) [[unlikely]] {
            return nullptr;
        }
        if (close_guard_field) [[unlikely]] {
            auto close_guard = JNI_CallStaticObjectMethod(env, close_guard_class, close_guard_get);
            if (!close_guard) [[unlikely]] {
                LOGE("Failed to initialize DexFile CloseGuard");
                env->DeleteLocalRef(java_dex_file);
                return nullptr;
            }
            JNI_SetObjectField(env, java_dex_file, close_guard_field, close_guard);
        }
        auto cookie = JNI_NewLongArray(env, dex_file_start_index + 1);
        if (dex_file_start_index != size_t(-1)) [[likely]] {
            cookie[oat_file_index] = 0;
            cookie[dex_file_start_index] = reinterpret_cast<jlong>(this);
            cookie.commit();
            JNI_SetObjectField(env, java_dex_file, cookie_field, cookie);
            if (internal_cookie_field) {
                JNI_SetObjectField(env, java_dex_file, internal_cookie_field, cookie);
            }
        } else {
            JNI_SetLongField(
                env, java_dex_file, cookie_field,
                static_cast<jlong>(reinterpret_cast<uintptr_t>(new std::vector{this})));
        }
        JNI_SetObjectField(env, java_dex_file, file_name_field, JNI_NewStringUTF(env, ""));
        return java_dex_file;
    }

    static bool SetTrusted(JNIEnv* env, jobject cookie) {
        if (!DexFile_setTrusted_) return false;
        DexFile_setTrusted_(env, nullptr, cookie);
        return true;
    }

    static bool Init(JNIEnv* env, const HookHandler& handler) {
        auto sdk_int = GetAndroidApiLevel();
        if (sdk_int >= kSdkPie) [[likely]] {
            if (!handler(DexFile_setTrusted_, true)) {
                LOGW("DexFile.setTrusted not found, MakeDexFileTrusted will not work.");
            }
        }
        if (sdk_int >= kSdkOreo) [[likely]] {
            return true;
        }
        if (!handler(OpenMemory_, OpenMemoryRaw_, OpenMemoryWithoutOdex_)) [[unlikely]] {
            LOGE("Failed to find OpenMemory");
            return false;
        }
        dex_file_class = JNI_NewGlobalRef(env, JNI_FindClass(env, "dalvik/system/DexFile"));
        if (!dex_file_class) [[unlikely]] {
            return false;
        }
        if (sdk_int <= kSdkNougat) [[unlikely]] {
            close_guard_field =
                env->GetFieldID(dex_file_class, "guard", "Ldalvik/system/CloseGuard;");
            if (close_guard_field) [[likely]] {
                close_guard_class =
                    JNI_NewGlobalRef(env, JNI_FindClass(env, "dalvik/system/CloseGuard"));
                if (!close_guard_class) [[unlikely]] {
                    return false;
                }
                close_guard_get = JNI_GetStaticMethodID(env, close_guard_class, "get",
                                                        "()Ldalvik/system/CloseGuard;");
                if (!close_guard_get) [[unlikely]] {
                    return false;
                }
            } else {
                env->ExceptionClear();
            }
        }
        if (sdk_int >= kSdkMarshmallow) [[unlikely]] {
            cookie_field = JNI_GetFieldID(env, dex_file_class, "mCookie", "Ljava/lang/Object;");
        } else {
            cookie_field = JNI_GetFieldID(env, dex_file_class, "mCookie", "J");
            dex_file_start_index = -1;
        }
        if (!cookie_field) [[unlikely]] {
            return false;
        }
        file_name_field = JNI_GetFieldID(env, dex_file_class, "mFileName", "Ljava/lang/String;");
        if (!file_name_field) [[unlikely]] {
            return false;
        }
        if (sdk_int >= kSdkNougat) [[likely]] {
            internal_cookie_field =
                JNI_GetFieldID(env, dex_file_class, "mInternalCookie", "Ljava/lang/Object;");
            if (!internal_cookie_field) [[unlikely]] {
                return false;
            }
            dex_file_start_index = 1u;
        }
        return true;
    }

private:
    inline static jclass dex_file_class = nullptr;
    inline static jclass close_guard_class = nullptr;
    inline static jmethodID close_guard_get = nullptr;
    inline static jfieldID close_guard_field = nullptr;
    inline static jfieldID cookie_field = nullptr;
    inline static jfieldID file_name_field = nullptr;
    inline static jfieldID internal_cookie_field = nullptr;
    inline static size_t oat_file_index = 0u;
    inline static size_t dex_file_start_index = 0u;
};
}  // namespace lsplant::art

// ====================== art/runtime/class_linker.cxx ======================

#include <sys/types.h>

#include "logging.hpp"




namespace lsplant::art {
class ClassLinker {
private:
    inline static auto SetEntryPointsToInterpreter_ =
        "_ZNK3art11ClassLinker27SetEntryPointsToInterpreterEPNS_9ArtMethodE"_sym.as<void(ClassLinker::*)(ArtMethod *)>;

    inline static auto ShouldUseInterpreterEntrypoint_ =
        "_ZN3art11ClassLinker30ShouldUseInterpreterEntrypointEPNS_9ArtMethodEPKv"_sym.hook->*[]
        <Backup auto backup>
        (ArtMethod *art_method, const void *quick_code)static -> bool {
            if (quick_code != nullptr && IsHooked(art_method)) [[unlikely]] {
                return false;
            }
            return backup(art_method, quick_code);
        };

    inline static auto art_quick_to_interpreter_bridge_ =
            "art_quick_to_interpreter_bridge"_sym.as<void(void *)>;

    inline static auto GetOptimizedCodeFor_ =
        "_ZN3art15instrumentation15Instrumentation19GetOptimizedCodeForEPNS_9ArtMethodE"_sym
            .as<void *(ArtMethod *)>;

    inline static auto GetOptimizedCodeForL_ =
        "_ZN3art15instrumentationL19GetOptimizedCodeForEPNS_9ArtMethodE"_sym
            .as<void *(ArtMethod *)>;

    inline static art::ArtMethod *MayGetBackup(art::ArtMethod *method) {
        if (auto backup = IsHooked(method); backup) [[unlikely]] {
            method = backup;
            LOGV("propagate native method: %s", method->PrettyMethod(true).data());
        }
        return method;
    }

    inline static auto RegisterNativeThread_ =
        "_ZN3art6mirror9ArtMethod14RegisterNativeEPNS_6ThreadEPKvb"_sym.hook->*[]
        <MemBackup auto backup>
        (ArtMethod *method, Thread *thread, const void *native_method,
         bool is_fast) static -> void {
            return backup(MayGetBackup(method), thread, native_method, is_fast);
        };

    inline static auto UnregisterNativeThread_ =
        "_ZN3art6mirror9ArtMethod16UnregisterNativeEPNS_6ThreadE"_sym.hook->*[]
        <MemBackup auto backup>
        (ArtMethod *method, Thread *thread) static -> void {
            return backup(MayGetBackup(method), thread);
        };

    inline static auto RegisterNativeFast_ =
        "_ZN3art9ArtMethod14RegisterNativeEPKvb"_sym.hook->*[]
        <MemBackup auto backup>
        (ArtMethod *method, const void *native_method, bool is_fast) static -> void {
            return backup(MayGetBackup(method), native_method, is_fast);
        };

    inline static auto RegisterNativeFastWithReturn_ =
        "_ZN3art9ArtMethod14RegisterNativeEPKvb"_sym.hook->*[]
        <MemBackup auto backup>
        (ArtMethod *method, const void *native_method,
         bool is_fast) static -> const void * {
            return backup(MayGetBackup(method), native_method, is_fast);
        };

    inline static auto RegisterNative_ =
        "_ZN3art9ArtMethod14RegisterNativeEPKv"_sym.hook->*[]
        <MemBackup auto backup>
        (ArtMethod *method, const void *native_method) static -> const void * {
            return backup(MayGetBackup(method), native_method);
        };

    inline static auto UnregisterNative_ =
        "_ZN3art9ArtMethod16UnregisterNativeEv"_sym.hook->*[]
        <MemBackup auto backup>
        (ArtMethod *method) static -> void {
            return backup(MayGetBackup(method));
        };

    inline static auto RegisterNativeClassLinker_ =
        "_ZN3art11ClassLinker14RegisterNativeEPNS_6ThreadEPNS_9ArtMethodEPKv"_sym.hook->*[]
        <MemBackup auto backup>
        (ClassLinker *thiz, Thread *self, ArtMethod *method, const void *native_method) static -> const void *{
            return backup(thiz, self, MayGetBackup(method), native_method);
        };

    inline static auto UnregisterNativeClassLinker_ =
        "_ZN3art11ClassLinker16UnregisterNativeEPNS_6ThreadEPNS_9ArtMethodE"_sym.hook->*[]
        <MemBackup auto backup>
        (ClassLinker *thiz, Thread *self, ArtMethod *method) static -> void {
            return backup(thiz, self, MayGetBackup(method));
        };

    static void RestoreBackup(const dex::ClassDef *class_def, art::Thread *self) {
        auto methods = mirror::Class::PopBackup(class_def, self);
        for (const auto &[art_method, old_trampoline] : methods) {
            auto new_trampoline = art_method->GetEntryPoint();
            art_method->SetEntryPoint(old_trampoline);
            auto deoptimized = IsDeoptimized(art_method);
            auto backup_method = IsHooked(art_method);
            if (backup_method) {
                // If deoptimized, the backup entrypoint should be already set to interpreter
                if (!deoptimized && new_trampoline != old_trampoline) [[unlikely]] {
                    LOGV("propagate entrypoint for orig %p backup %p", art_method, backup_method);
                    backup_method->SetEntryPoint(new_trampoline);
                }
            } else if (deoptimized) {
                if (new_trampoline != &art_quick_to_interpreter_bridge_ && !art_method->IsNative()) {
                    LOGV("re-deoptimize for %p", art_method);
                    SetEntryPointsToInterpreter(art_method);
                }
            }
        }
    }

    inline static auto FixupStaticTrampolines_ =
        "_ZN3art11ClassLinker22FixupStaticTrampolinesENS_6ObjPtrINS_6mirror5ClassEEE"_sym.hook->*[]
        <MemBackup auto backup>
        (ClassLinker *thiz, ObjPtr<mirror::Class> mirror_class) static -> void {
            backup(thiz, mirror_class);
            RestoreBackup(mirror_class->GetClassDef(), nullptr);
        };

#ifdef __i386__
    // regparm(3) assigns EAX, EDX, ECX. The unused first argument leaves
    // self in EDX and this in ECX, matching ART's internal fastcc ABI.
    inline static auto FixupStaticTrampolinesWithThread_ =
        "_ZN3art11ClassLinker22FixupStaticTrampolinesEPNS_6ThreadENS_6ObjPtrINS_6mirror5ClassEEE"_sym.raw_hook->*[]
        <Backup auto backup> [[gnu::regparm(3), gnu::force_align_arg_pointer, gnu::noinline]]
        (void *, Thread *register_self, ClassLinker *register_this,
         void *stack_this_or_class, Thread *stack_self,
         ObjPtr<mirror::Class> stack_class) static -> void {
            HookHandler::WaitForInitialization();

            // Forward both layouts; ART consumes only the slots belonging to its ABI.
            backup(nullptr, register_self, register_this, stack_this_or_class, stack_self,
                   stack_class);
            RestoreBackup(nullptr, Thread::Current());
        };
#else
    inline static auto FixupStaticTrampolinesWithThread_ =
        "_ZN3art11ClassLinker22FixupStaticTrampolinesEPNS_6ThreadENS_6ObjPtrINS_6mirror5ClassEEE"_sym.hook->*[]
        <MemBackup auto backup>
        (ClassLinker *thiz, Thread *self, ObjPtr<mirror::Class> mirror_class) static -> void {
            backup(thiz, self, mirror_class);
            RestoreBackup(mirror_class->GetClassDef(), self);
        };
#endif

    inline static auto FixupStaticTrampolinesRaw_ =
        "_ZN3art11ClassLinker22FixupStaticTrampolinesEPNS_6mirror5ClassE"_sym.hook->*[]
        <MemBackup auto backup>
        (ClassLinker *thiz, mirror::Class *mirror_class)static -> void {
            backup(thiz, mirror_class);
            RestoreBackup(mirror_class->GetClassDef(), nullptr);
        };

    inline static auto AdjustThreadVisibilityCounter_ =
        ("_ZN3art11ClassLinker26VisiblyInitializedCallback29AdjustThreadVisibilityCounterEPNS_6ThreadEi"_sym |
         "_ZN3art11ClassLinker26VisiblyInitializedCallback29AdjustThreadVisibilityCounterEPNS_6ThreadEl"_sym).hook->*[]
         <MemBackup auto backup>
         (ClassLinker *thiz, Thread *self, ssize_t adjustment) static -> void {
            backup(thiz, self, adjustment);
            RestoreBackup(nullptr, self);
        };

    inline static auto MarkVisiblyInitialized_ =
        "_ZN3art11ClassLinker26VisiblyInitializedCallback22MarkVisiblyInitializedEPNS_6ThreadE"_sym.hook->*[]
        <MemBackup auto backup>
        (ClassLinker *thiz, Thread *self) static -> void {
            backup(thiz, self);
            RestoreBackup(nullptr, self);
        };

    static void *GetOptimizedCodeFor(ArtMethod *method) {
        if constexpr (is_arch_v<Arch::kX86>) {
            extern void *(*get_optimized_code_for)(ArtMethod *)asm(
                "lsplant_bridge_get_optimized_code_for");
            get_optimized_code_for =
                GetOptimizedCodeFor_ ? &GetOptimizedCodeFor_ : &GetOptimizedCodeForL_;
            return [] [[gnu::naked]] (ArtMethod * method) static -> void * {
                asm volatile(R"(
                    pushl   %ebx
                    pushl   %ecx
                    pushl   %edx
                    pushl   %esi
                    pushl   %edi
                    pushl   %ebp

                    calll   1f
                1:
                    popl    %eax
                    addl    $_GLOBAL_OFFSET_TABLE_+[.-1b], %eax
                    movl    lsplant_bridge_get_optimized_code_for@GOT(%eax), %eax
                    movl    (%eax), %eax

                    movl    28(%esp), %ecx
                    pushl   %ecx
                    calll   *%eax
                    addl    $4, %esp

                    popl    %ebp
                    popl    %edi
                    popl    %esi
                    popl    %edx
                    popl    %ecx
                    popl    %ebx
                    retl

                    .bss
                    .global lsplant_bridge_get_optimized_code_for
                    .hidden lsplant_bridge_get_optimized_code_for
                    .common lsplant_bridge_get_optimized_code_for, 4, 4
                    .previous
                )");
            }(method);
        } else if (GetOptimizedCodeFor_) [[likely]] {
            return GetOptimizedCodeFor_(method);
        } else {
            return GetOptimizedCodeForL_(method);
        }
    }

public:
    static bool Init(JNIEnv *env, const HookHandler &handler) {
        if (!handler(SetEntryPointsToInterpreter_)) [[likely]] {
            if (handler(GetOptimizedCodeFor_, GetOptimizedCodeForL_, true)) [[likely]] {
                auto obj = JNI_FindClass(env, "java/lang/Object");
                if (!obj) {
                    return false;
                }
                auto method = JNI_GetMethodID(env, obj, "equals", "(Ljava/lang/Object;)Z");
                if (!method) {
                    return false;
                }
                auto dummy = ArtMethod::FromReflectedMethod(
                        env, JNI_ToReflectedMethod(env, obj, method, false).get())->Clone();
                JavaDebuggableGuard guard;
                // just in case
                dummy->SetNonNative();
                art_quick_to_interpreter_bridge_ = GetOptimizedCodeFor(dummy.get());
            } else if (!handler(art_quick_to_interpreter_bridge_)) [[unlikely]] {
                return false;
            }
            LOGD("art_quick_to_interpreter_bridge = %p", &art_quick_to_interpreter_bridge_);
        }
        return true;
    }

    static bool InitHooks(const HookHandler &handler) {
        int sdk_int = GetAndroidApiLevel();

        if (sdk_int >= kSdkNougat && sdk_int < kSdkTiramisu) {
            handler(ShouldUseInterpreterEntrypoint_);
        }

        // ART may inline these methods, so their absence is not an initialization failure.
        handler(FixupStaticTrampolinesWithThread_, FixupStaticTrampolines_,
                FixupStaticTrampolinesRaw_);

        auto register_native_hooked = sdk_int >= kSdkOreo && sdk_int < kSdkPie
                                          ? handler(RegisterNativeFastWithReturn_)
                                          : handler(RegisterNativeClassLinker_, RegisterNative_,
                                                    RegisterNativeFast_, RegisterNativeThread_);
        if (!register_native_hooked ||
            !handler(UnregisterNativeClassLinker_, UnregisterNative_,
                     UnregisterNativeThread_)) {
            return false;
        }

        if (sdk_int >= kSdkR) {
            if constexpr (!is_arch_v<Arch::kX86, Arch::kAmd64>) {
                // fixup static trampoline may have been inlined
                handler(AdjustThreadVisibilityCounter_, MarkVisiblyInitialized_);
            }
        }

        return true;
    }

    [[gnu::always_inline]] static bool SetEntryPointsToInterpreter(ArtMethod *art_method) {
        if (art_method->IsNative()) {
            return false;
        }
        if (SetEntryPointsToInterpreter_) [[likely]] {
            SetEntryPointsToInterpreter_(nullptr, art_method);
            return true;
        }
        // Android 13
        if (art_quick_to_interpreter_bridge_) [[likely]] {
            LOGV("deoptimize method %s from %p to %p", art_method->PrettyMethod(true).data(),
                 art_method->GetEntryPoint(), &art_quick_to_interpreter_bridge_);
            art_method->SetEntryPoint(
                reinterpret_cast<void *>(&art_quick_to_interpreter_bridge_));
            return true;
        }
        return false;
    }
};
}  // namespace lsplant::art

// ====================== art/runtime/jit/jit.cxx ======================

#include "logging.hpp"




namespace lsplant::art::jit {
enum class CompilationKind {
    kUnknown = -1,
};

class Jit {
    inline static auto kOptimized{CompilationKind::kUnknown};

    inline static auto EnqueueBaselineCompilation_ =
        "_ZN3art3jit3Jit26EnqueueBaselineCompilationEPNS_9ArtMethodEPNS_6ThreadE"_sym
            .as<void (Jit::*)(ArtMethod *, Thread *)>;

    inline static auto EnqueueOptimizedCompilation_ =
        "_ZN3art3jit3Jit27EnqueueOptimizedCompilationEPNS_9ArtMethodEPNS_6ThreadE"_sym.hook->*[]
        <MemBackup auto backup>
        (Jit *thiz, ArtMethod *method, Thread *self) static -> void {
            if (auto target = IsBackup(method); target) [[unlikely]] {
                LOGD("Propagate enqueue compilation: %p -> %p", method, target);
                method = target;
            }
            return backup(thiz, method, self);
        };

    inline static auto AddCompileTask_ =
        "_ZN3art3jit3Jit14AddCompileTaskEPNS_6ThreadEPNS_9ArtMethodENS_15CompilationKindEb"_sym.hook->*[]
        <MemBackup auto backup>
        (Jit *thiz, Thread *self, ArtMethod *method, CompilationKind compilation_kind, bool precompile) static -> void {
            if (compilation_kind == kOptimized && !precompile) {
                if (auto b = IsHooked(method); b) [[unlikely]] {
                    LOGD("Propagate compile task: %p -> %p", method, b);
                    method = b;
                }
            }
            return backup(thiz, self, method, compilation_kind, precompile);
        };

public:
    static bool Init(const HookHandler &handler) {
        auto sdk_int = GetAndroidApiLevel();

        if (sdk_int >= kSdkCinnamonBun || handler(EnqueueBaselineCompilation_)) [[likely]] {
            kOptimized = static_cast<CompilationKind>(3);
        } else {
            kOptimized = static_cast<CompilationKind>(2);
        }

        if (sdk_int <= kSdkUpsideDownCake) [[likely]] {
            handler(EnqueueOptimizedCompilation_);
            handler(AddCompileTask_);
        }
        return true;
    }
};
}  // namespace lsplant::art::jit

// ====================== art/runtime/jit/jit_code_cache.cxx ======================

#include "logging.hpp"




namespace lsplant::art::jit {
class JitCodeCache {
    inline static auto MoveObsoleteMethod_ =
            "_ZN3art3jit12JitCodeCache18MoveObsoleteMethodEPNS_9ArtMethodES3_"_sym.as<void(JitCodeCache::*)(ArtMethod *, ArtMethod *)>;

    static void MoveObsoleteMethods(JitCodeCache *thiz) {
        auto movements = GetJitMovements();
        LOGD("Before jit cache collection, moving %zu hooked methods", movements.size());
        for (auto [target, backup] : movements) {
            if (MoveObsoleteMethod_) [[likely]]
                MoveObsoleteMethod_(thiz, target, backup);
            else {
                backup->SetData(backup->GetData());
                target->SetData(nullptr);
            }
        }
    }

    inline static auto GarbageCollectCache_ =
            "_ZN3art3jit12JitCodeCache19GarbageCollectCacheEPNS_6ThreadE"_sym.hook->*[]
        <MemBackup auto backup>
        (JitCodeCache *thiz, Thread *self) static -> void {
            MoveObsoleteMethods(thiz);
            backup(thiz, self);
        };

    inline static auto DoCollection_ =
            "_ZN3art3jit12JitCodeCache12DoCollectionEPNS_6ThreadE"_sym.hook->*[]
        <MemBackup auto backup>
        (JitCodeCache *thiz, Thread *self) static -> void {
            MoveObsoleteMethods(thiz);
            backup(thiz, self);
        };

public:
    static bool Init(const HookHandler &handler) {
        auto sdk_int = GetAndroidApiLevel();
        if (sdk_int >= kSdkOreo) [[likely]] {
            if (!handler(MoveObsoleteMethod_)) [[unlikely]] {
                return false;
            }
        }
        if (sdk_int >= kSdkNougat) [[likely]] {
            if (!handler(GarbageCollectCache_, DoCollection_)) [[unlikely]] {
                return false;
            }
        }
        return true;
    }
};
}  // namespace lsplant::art::jit

// ====================== art/runtime/jni/jni_id_manager.cxx ======================

#include "logging.hpp"




namespace lsplant::art::jni {

class JniIdManager {
private:
    inline static auto EncodeGenericId_ =
        ("_ZN3art3jni12JniIdManager15EncodeGenericIdINS_9ArtMethodEEEjNS_16ReflectiveHandleIT_EE"_sym |
         "_ZN3art3jni12JniIdManager15EncodeGenericIdINS_9ArtMethodEEEmNS_16ReflectiveHandleIT_EE"_sym)
            .hook
            ->*[]<MemBackup auto backup>(JniIdManager *thiz,
                                         ReflectiveHandle<ArtMethod> method) static -> uintptr_t {
        if (auto *target = IsBackup(method.Get()); target) {
            LOGD("get generic id for %s", method.Get()->PrettyMethod().c_str());
            method.Set(target);
        }
        return backup(thiz, method);
    };

    inline static auto EncodeGenericIdWithClass_ =
        ("_ZN3art3jni12JniIdManager15EncodeGenericIdINS_9ArtMethodEEEjNS_6HandleINS_6mirror5ClassEEENS_16ReflectiveHandleIT_EE"_sym |
         "_ZN3art3jni12JniIdManager15EncodeGenericIdINS_9ArtMethodEEEmNS_6HandleINS_6mirror5ClassEEENS_16ReflectiveHandleIT_EE"_sym)
            .hook
            ->*[]<MemBackup auto backup>(JniIdManager *thiz, Handle<mirror::Class> klass,
                                         ReflectiveHandle<ArtMethod> method) static -> uintptr_t {
        if (auto *target = IsBackup(method.Get()); target) {
            LOGD("get generic id for %s", method.Get()->PrettyMethod().c_str());
            method.Set(target);
        }
        return backup(thiz, klass, method);
    };

public:
    static bool Init(bool java_debuggable, const HookHandler &handler) {
        int sdk_int = GetAndroidApiLevel();
        if (sdk_int >= kSdkR) {
            if (java_debuggable && !handler(EncodeGenericIdWithClass_, EncodeGenericId_)) {
                LOGW("Failed to hook EncodeGenericId, attaching debugger may crash the process");
            }
        }
        return true;
    }
};

}  // namespace lsplant::art::jni

// ====================== art/runtime/thread_list.cxx ======================




namespace lsplant::art::thread_list {

class ScopedSuspendAll {
    inline static auto constructor_ =
            "_ZN3art16ScopedSuspendAllC2EPKcb"_sym.as<void(ScopedSuspendAll::*)(const char *, bool)>;

    inline static auto destructor_ =
            "_ZN3art16ScopedSuspendAllD2Ev"_sym.as<void(ScopedSuspendAll::*)()>;

    inline static auto SuspendVM_ = "_ZN3art3Dbg9SuspendVMEv"_sym.as<void()>;
    inline static auto ResumeVM_ = "_ZN3art3Dbg8ResumeVMEv"_sym.as<void()>;

public:
    ScopedSuspendAll(const char *cause, bool long_suspend) {
        if (constructor_) {
            constructor_(this, cause, long_suspend);
        } else if (SuspendVM_) {
            SuspendVM_();
        }
    }

    ~ScopedSuspendAll() {
        if (destructor_) {
            destructor_(this);
        } else if (ResumeVM_) {
            ResumeVM_();
        }
    }

    static bool Init(const HookHandler &handler) {
        if (!handler(constructor_, SuspendVM_)) [[unlikely]] {
            return false;
        }
        if (!handler(destructor_, ResumeVM_)) [[unlikely]] {
            return false;
        }
        return true;
    }
};

}  // namespace lsplant::art::thread_list

// ====================== art/runtime/gc/scoped_gc_critical_section.cxx ======================

#include <android/api-level.h>




namespace lsplant::art::gc {
// Which types of collections are able to be performed.
enum CollectorType {
    // No collector selected.
    kCollectorTypeNone,
    // Non concurrent mark-sweep.
    kCollectorTypeMS,
    // Concurrent mark-sweep.
    kCollectorTypeCMS,
    // Semi-space / mark-sweep hybrid, enables compaction.
    kCollectorTypeSS,
    // Heap trimming collector, doesn't do any actual collecting.
    kCollectorTypeHeapTrim,
    // A (mostly) concurrent copying collector.
    kCollectorTypeCC,
    // The background compaction of the concurrent copying collector.
    kCollectorTypeCCBackground,
    // Instrumentation critical section fake collector.
    kCollectorTypeInstrumentation,
    // Fake collector for adding or removing application image spaces.
    kCollectorTypeAddRemoveAppImageSpace,
    // Fake collector used to implement exclusion between GC and debugger.
    kCollectorTypeDebugger,
    // A homogeneous space compaction collector used in background transition
    // when both foreground and background collector are CMS.
    kCollectorTypeHomogeneousSpaceCompact,
    // Class linker fake collector.
    kCollectorTypeClassLinker,
    // JIT Code cache fake collector.
    kCollectorTypeJitCodeCache,
    // Hprof fake collector.
    kCollectorTypeHprof,
    // Fake collector for installing/removing a system-weak holder.
    kCollectorTypeAddRemoveSystemWeakHolder,
    // Fake collector type for GetObjectsAllocated
    kCollectorTypeGetObjectsAllocated,
    // Fake collector type for ScopedGCCriticalSection
    kCollectorTypeCriticalSection,
};

// What caused the GC?
enum GcCause {
    // Invalid GC cause used as a placeholder.
    kGcCauseNone,
    // GC triggered by a failed allocation. Thread doing allocation is blocked waiting for GC before
    // retrying allocation.
    kGcCauseForAlloc,
    // A background GC trying to ensure there is free memory ahead of allocations.
    kGcCauseBackground,
    // An explicit System.gc() call.
    kGcCauseExplicit,
    // GC triggered for a native allocation when NativeAllocationGcWatermark is exceeded.
    // (This may be a blocking GC depending on whether we run a non-concurrent collector).
    kGcCauseForNativeAlloc,
    // GC triggered for a collector transition.
    kGcCauseCollectorTransition,
    // Not a real GC cause, used when we disable moving GC (currently for
    // GetPrimitiveArrayCritical).
    kGcCauseDisableMovingGc,
    // Not a real GC cause, used when we trim the heap.
    kGcCauseTrim,
    // Not a real GC cause, used to implement exclusion between GC and instrumentation.
    kGcCauseInstrumentation,
    // Not a real GC cause, used to add or remove app image spaces.
    kGcCauseAddRemoveAppImageSpace,
    // Not a real GC cause, used to implement exclusion between GC and debugger.
    kGcCauseDebugger,
    // GC triggered for background transition when both foreground and background collector are CMS.
    kGcCauseHomogeneousSpaceCompact,
    // Class linker cause, used to guard filling art methods with special values.
    kGcCauseClassLinker,
    // Not a real GC cause, used to implement exclusion between code cache metadata and GC.
    kGcCauseJitCodeCache,
    // Not a real GC cause, used to add or remove system-weak holders.
    kGcCauseAddRemoveSystemWeakHolder,
    // Not a real GC cause, used to prevent hprof running in the middle of GC.
    kGcCauseHprof,
    // Not a real GC cause, used to prevent GetObjectsAllocated running in the middle of GC.
    kGcCauseGetObjectsAllocated,
    // GC cause for the profile saver.
    kGcCauseProfileSaver,
};

class GCCriticalSection {
private:
    [[maybe_unused]] void *self_;
    [[maybe_unused]] const char *section_name_;
};

class ScopedGCCriticalSection {
    inline static auto constructor_ =
            "_ZN3art2gc23ScopedGCCriticalSectionC2EPNS_6ThreadENS0_7GcCauseENS0_13CollectorTypeE"_sym.as<void(ScopedGCCriticalSection::*)(Thread *, GcCause, CollectorType)>;
    inline static auto destructor_ =
            "_ZN3art2gc23ScopedGCCriticalSectionD2Ev"_sym.as<void(ScopedGCCriticalSection::*)()>;

public:
    ScopedGCCriticalSection(Thread *self, GcCause cause, CollectorType collector_type) {
        if (constructor_) {
            constructor_(this, self, cause, collector_type);
        }
    }

    ~ScopedGCCriticalSection() {
        if (destructor_) destructor_(this);
    }

    static bool Init(const HookHandler &handler) {
        // for Android M, it's safe to not found since we have suspendVM & resumeVM
        auto sdk_int = GetAndroidApiLevel();
        if (sdk_int >= kSdkNougat) [[likely]] {
            if (!handler(constructor_) || !handler(destructor_)) {
                return false;
            }
        }
        return true;
    }

private:
    [[maybe_unused]] GCCriticalSection critical_section_;
    [[maybe_unused]] const char *old_no_suspend_reason_;
};
}  // namespace lsplant::art::gc

// ====================== lsplant.cc ======================

#include "lsplant.hpp"

#include <fcntl.h>
#include <jni.h>
#include <linux/ashmem.h>
#include <limits.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/system_properties.h>
#include <sys/utsname.h>
#include <syscall.h>
#include <unistd.h>

#include "logging.hpp"





namespace lsplant {

using art::ArtMethod;
using art::ClassLinker;
using art::DexFile;
using art::Instrumentation;
using art::JavaDebuggableGuard;
using art::Runtime;
using art::Thread;
using art::gc::ScopedGCCriticalSection;
using art::jit::Jit;
using art::jit::JitCodeCache;
using art::jni::JniIdManager;
using art::mirror::Class;
using art::thread_list::ScopedSuspendAll;

using namespace std::string_literals;
using namespace std::string_view_literals;

namespace {
template <typename T, T... chars>
inline consteval auto operator""_uarr() {
    return std::array<uint8_t, sizeof...(chars)>{static_cast<uint8_t>(chars)...};
}

consteval inline auto GetTrampoline() {
    if constexpr (is_arch_v<Arch::kArm>) {
        return std::make_tuple("\x00\x00\x9f\xe5\x00\xf0\x90\xe5\x78\x56\x34\x12"_uarr,
                               // NOLINTNEXTLINE
                               uint8_t{32u}, uintptr_t{8u});
    }
    if constexpr (is_arch_v<Arch::kAArch64>) {
        return std::make_tuple(
            "\x60\x00\x00\x58\x10\x00\x40\xf8\x00\x02\x1f\xd6\x78\x56\x34\x12\x78\x56\x34\x12"_uarr,
            // NOLINTNEXTLINE
            uint8_t{44u}, uintptr_t{12u});
    }
    if constexpr (is_arch_v<Arch::kX86>) {
        return std::make_tuple("\xb8\x78\x56\x34\x12\xff\x70\x00\xc3"_uarr,
                               // NOLINTNEXTLINE
                               uint8_t{56u}, uintptr_t{1u});
    }
    if constexpr (is_arch_v<Arch::kAmd64>) {
        return std::make_tuple("\x48\xbf\x78\x56\x34\x12\x78\x56\x34\x12\xff\x77\x00\xc3"_uarr,
                               // NOLINTNEXTLINE
                               uint8_t{96u}, uintptr_t{2u});
    }
    if constexpr (is_arch_v<Arch::kRiscv64>) {
        return std::make_tuple(
            "\x17\x05\x00\x00\x03\x35\x05\x01\x83\x3f\x05\x00\x67\x80\x0f\x00\x78\x56\x34\x12\x78\x56\x34\x12"_uarr,
            // NOLINTNEXTLINE
            uint8_t{84u}, uintptr_t{16u});
    }
}

auto [trampoline, entry_point_offset, art_method_offset] = GetTrampoline();

jmethodID method_get_name = nullptr;
jmethodID method_get_declaring_class = nullptr;
jmethodID class_get_name = nullptr;
jmethodID class_get_class_loader = nullptr;
jmethodID class_get_declared_constructors = nullptr;
jfieldID class_access_flags = nullptr;
jmethodID dex_file_init_with_cl = nullptr;
jmethodID dex_file_init = nullptr;
jmethodID load_class = nullptr;
jmethodID set_accessible = nullptr;
jclass executable = nullptr;

// for proxy method
jmethodID method_get_parameter_types = nullptr;
jmethodID method_get_return_type = nullptr;
// for old platform
jmethodID path_class_loader_init = nullptr;

constexpr auto kInternalMethods = std::make_tuple(
    &method_get_name, &method_get_declaring_class, &class_get_name, &class_get_class_loader,
    &class_get_declared_constructors, &dex_file_init, &dex_file_init_with_cl, &load_class,
    &set_accessible, &method_get_parameter_types, &method_get_return_type, &path_class_loader_init);

std::string generated_class_name;
std::string generated_source_name;
std::string generated_field_name;
std::string generated_method_name;

InitInfo::MemoryAllocator executable_memory_allocator;
InitInfo::MemoryRecycler executable_memory_recycler;

bool InitConfig(const InitInfo &info) {
    if (info.generated_class_name.empty()) {
        LOGE("generated class name cannot be empty");
        return false;
    }
    if (info.generated_field_name.empty()) {
        LOGE("generated field name cannot be empty");
        return false;
    }
    if (info.generated_method_name.empty()) {
        LOGE("generated method name cannot be empty");
        return false;
    }
    if (info.executable_memory_allocator && !info.executable_memory_recycler) {
        LOGE("executable memory recycler cannot be null");
        return false;
    }
    generated_class_name = info.generated_class_name;
    generated_field_name = info.generated_field_name;
    generated_method_name = info.generated_method_name;
    generated_source_name = info.generated_source_name;
    executable_memory_allocator = info.executable_memory_allocator;
    executable_memory_recycler = info.executable_memory_recycler;
    return true;
}

bool InitJNI(JNIEnv *env) {
    int sdk_int = GetAndroidApiLevel();
    if (sdk_int >= kSdkOreo) {
        executable = JNI_NewGlobalRef(env, JNI_FindClass(env, "java/lang/reflect/Executable"));
    } else {
        executable = JNI_NewGlobalRef(env, JNI_FindClass(env, "java/lang/reflect/AbstractMethod"));
    }
    if (!executable) {
        LOGE("Failed to find Executable/AbstractMethod");
        return false;
    }

    if (method_get_name = JNI_GetMethodID(env, executable, "getName", "()Ljava/lang/String;");
        !method_get_name) {
        LOGE("Failed to find getName method");
        return false;
    }
    if (method_get_declaring_class =
            JNI_GetMethodID(env, executable, "getDeclaringClass", "()Ljava/lang/Class;");
        !method_get_declaring_class) {
        LOGE("Failed to find getDeclaringClass method");
        return false;
    }
    if (method_get_parameter_types =
            JNI_GetMethodID(env, executable, "getParameterTypes", "()[Ljava/lang/Class;");
        !method_get_parameter_types) {
        LOGE("Failed to find getParameterTypes method");
        return false;
    }
    if (method_get_return_type =
            JNI_GetMethodID(env, JNI_FindClass(env, "java/lang/reflect/Method"), "getReturnType",
                            "()Ljava/lang/Class;");
        !method_get_return_type) {
        LOGE("Failed to find getReturnType method");
        return false;
    }
    auto clazz = JNI_FindClass(env, "java/lang/Class");
    if (!clazz) {
        LOGE("Failed to find Class");
        return false;
    }

    if (class_get_class_loader =
            JNI_GetMethodID(env, clazz, "getClassLoader", "()Ljava/lang/ClassLoader;");
        !class_get_class_loader) {
        LOGE("Failed to find getClassLoader");
        return false;
    }

    if (class_get_declared_constructors = JNI_GetMethodID(env, clazz, "getDeclaredConstructors",
                                                          "()[Ljava/lang/reflect/Constructor;");
        !class_get_declared_constructors) {
        LOGE("Failed to find getDeclaredConstructors");
        return false;
    }

    if (class_get_name = JNI_GetMethodID(env, clazz, "getName", "()Ljava/lang/String;");
        !class_get_name) {
        LOGE("Failed to find getName");
        return false;
    }

    if (class_access_flags = JNI_GetFieldID(env, clazz, "accessFlags", "I"); !class_access_flags) {
        LOGE("Failed to find Class.accessFlags");
        return false;
    }
    auto path_class_loader = JNI_FindClass(env, "dalvik/system/PathClassLoader");
    if (!path_class_loader) {
        LOGE("Failed to find PathClassLoader");
        return false;
    }
    if (path_class_loader_init = JNI_GetMethodID(env, path_class_loader, "<init>",
                                                 "(Ljava/lang/String;Ljava/lang/ClassLoader;)V");
        !path_class_loader_init) {
        LOGE("Failed to find PathClassLoader.<init>");
        return false;
    }
    auto dex_file_class = JNI_FindClass(env, "dalvik/system/DexFile");
    if (!dex_file_class) {
        LOGE("Failed to find DexFile");
        return false;
    }
    if (sdk_int >= kSdkQ) {
        dex_file_init_with_cl = JNI_GetMethodID(
            env, dex_file_class, "<init>",
            "([Ljava/nio/ByteBuffer;Ljava/lang/ClassLoader;[Ldalvik/system/DexPathList$Element;)V");
    } else if (sdk_int >= kSdkOreo) {
        dex_file_init = JNI_GetMethodID(env, dex_file_class, "<init>", "(Ljava/nio/ByteBuffer;)V");
    }
    if (sdk_int >= kSdkOreo && !dex_file_init_with_cl && !dex_file_init) {
        LOGE("Failed to find DexFile.<init>");
        return false;
    }
    if (load_class =
            JNI_GetMethodID(env, dex_file_class, "loadClass",
                            "(Ljava/lang/String;Ljava/lang/ClassLoader;)Ljava/lang/Class;");
        !load_class) {
        LOGE("Failed to find a suitable way to load class");
        return false;
    }
    auto accessible_object = JNI_FindClass(env, "java/lang/reflect/AccessibleObject");
    if (!accessible_object) {
        LOGE("Failed to find AccessibleObject");
        return false;
    }
    if (set_accessible = JNI_GetMethodID(env, accessible_object, "setAccessible", "(Z)V");
        !set_accessible) {
        LOGE("Failed to find AccessibleObject.setAccessible");
        return false;
    }
    return true;
}

inline void UpdateTrampoline(uint8_t offset) {
    trampoline[entry_point_offset / CHAR_BIT] |= offset << (entry_point_offset % CHAR_BIT);
    trampoline[entry_point_offset / CHAR_BIT + 1] |=
        offset >> (CHAR_BIT - entry_point_offset % CHAR_BIT);
}

bool InitNative(JNIEnv *env, const HookHandler &handler) {
    // Complete JNI work, including local-reference cleanup, before installing any hooks.
    if (!ArtMethod::Init(env, handler)) {
        LOGE("Failed to init art method");
        return false;
    }
    UpdateTrampoline(ArtMethod::GetEntryPointOffset());
    if (!Thread::Init(handler)) {
        LOGE("Failed to init thread");
        return false;
    }
    if (!Runtime::Init(handler)) {
        LOGE("Failed to init runtime");
        return false;
    }
    if (!ClassLinker::Init(env, handler)) {
        LOGE("Failed to init class linker");
        return false;
    }
    if (!ScopedSuspendAll::Init(handler)) {
        LOGE("Failed to init scoped suspend all");
        return false;
    }
    if (!ScopedGCCriticalSection::Init(handler)) {
        LOGE("Failed to init scoped gc critical section");
        return false;
    }
    if (!DexFile::Init(env, handler)) {
        LOGE("Failed to init dex file");
        return false;
    }
    const bool java_debuggable = IsJavaDebuggable(env);

    // Acquire ART's GC/suspension guards before a hook can block a runnable thread.
    // No JNI calls are allowed while these guards are held.
    ScopedGCCriticalSection section(Thread::Current(), art::gc::kGcCauseDebugger,
                                    art::gc::kCollectorTypeDebugger);
    ScopedSuspendAll suspend("LSPlant Init", false);
    // Release waiting callbacks before resuming threads or allowing GC, on every exit path.
    HookHandler::InitScope scope;

    ArtMethod::InitHooks(handler);
    if (!Class::Init(handler)) {
        LOGE("Failed to init mirror class");
        return false;
    }
    if (!ClassLinker::InitHooks(handler)) {
        LOGE("Failed to hook class linker");
        return false;
    }
    if (!JitCodeCache::Init(handler)) {
        LOGE("Failed to init jit code cache");
        return false;
    }
    if (!Jit::Init(handler)) {
        LOGE("Failed to init jit");
        return false;
    }
    if (!Instrumentation::Init(java_debuggable, handler)) {
        LOGE("Failed to init instrumentation");
        return false;
    }
    if (!JniIdManager::Init(java_debuggable, handler)) {
        LOGE("Failed to init jni id manager");
        return false;
    }

    // This should always be the last one
    if (java_debuggable) {
        // Make the runtime non-debuggable as a workaround
        // when ShouldUseInterpreterEntrypoint inlined
        Runtime::Current()->SetJavaDebuggable(Runtime::RuntimeDebugState::kNonJavaDebuggable);
    }
    return true;
}

std::tuple<jclass, jfieldID, jmethodID, jmethodID> BuildDex(JNIEnv *env, jobject class_loader,
                                                            std::string_view shorty, bool is_static,
                                                            std::string_view method_name,
                                                            std::string_view hooker_class,
                                                            std::string_view callback_name) {
    // NOLINTNEXTLINE
    using namespace startop::dex;

    if (shorty.empty()) {
        LOGE("Invalid shorty");
        return {nullptr, nullptr, nullptr, nullptr};
    }

    DexBuilder dex_file;

    auto parameter_types = std::vector<TypeDescriptor>();
    parameter_types.reserve(shorty.size() - 1);
    auto return_type =
        shorty[0] == 'L' ? TypeDescriptor::Object : TypeDescriptor::FromDescriptor(shorty[0]);
    if (!is_static) parameter_types.push_back(TypeDescriptor::Object);  // this object
    for (const char &param : shorty.substr(1)) {
        parameter_types.push_back(param == 'L'
                                      ? TypeDescriptor::Object
                                      : TypeDescriptor::FromDescriptor(static_cast<char>(param)));
    }

    ClassBuilder cbuilder{dex_file.MakeClass(generated_class_name)};
    if (!generated_source_name.empty()) cbuilder.set_source_file(generated_source_name);

    auto hooker_type = TypeDescriptor::FromClassname(hooker_class.data());

    auto *hooker_field = cbuilder.CreateField(generated_field_name, hooker_type)
                             .access_flags(dex::kAccStatic)
                             .Encode();

    auto hook_builder{cbuilder.CreateMethod(
        generated_method_name == "{target}"sv ? method_name.data() : generated_method_name,
        Prototype{return_type, parameter_types})};
    // allocate tmp first because of wide
    auto tmp{hook_builder.AllocRegister()};
    hook_builder.BuildConst(tmp, static_cast<int>(parameter_types.size()));
    auto hook_params_array{hook_builder.AllocRegister()};
    hook_builder.BuildNewArray(hook_params_array, TypeDescriptor::Object, tmp);
    for (size_t i = 0U, j = 0U; i < parameter_types.size(); ++i, ++j) {
        hook_builder.BuildBoxIfPrimitive(Value::Parameter(j), parameter_types[i],
                                         Value::Parameter(j));
        hook_builder.BuildConst(tmp, static_cast<int>(i));
        hook_builder.BuildAput(Instruction::Op::kAputObject, hook_params_array, Value::Parameter(j),
                               tmp);
        if (parameter_types[i].is_wide()) ++j;
    }
    auto handle_hook_method{dex_file.GetOrDeclareMethod(
        hooker_type, callback_name.data(),
        Prototype{TypeDescriptor::Object, TypeDescriptor::Object.ToArray()})};
    hook_builder.AddInstruction(
        Instruction::GetStaticObjectField(hooker_field->decl->orig_index, tmp));
    hook_builder.AddInstruction(
        Instruction::InvokeVirtualObject(handle_hook_method.id, tmp, tmp, hook_params_array));
    if (return_type == TypeDescriptor::Void) {
        hook_builder.BuildReturn();
    } else if (return_type.is_primitive()) {
        auto box_type{return_type.ToBoxType()};
        const ir::Type *type_def = dex_file.GetOrAddType(box_type);
        hook_builder.AddInstruction(Instruction::Cast(tmp, Value::Type(type_def->orig_index)));
        hook_builder.BuildUnBoxIfPrimitive(tmp, box_type, tmp);
        hook_builder.BuildReturn(tmp, false, return_type.is_wide());
    } else {
        const ir::Type *type_def = dex_file.GetOrAddType(return_type);
        hook_builder.AddInstruction(Instruction::Cast(tmp, Value::Type(type_def->orig_index)));
        hook_builder.BuildReturn(tmp, true);
    }
    auto *hook_method = hook_builder.Encode();

    auto backup_builder{cbuilder.CreateMethod("backup", Prototype{return_type, parameter_types})};
    if (return_type == TypeDescriptor::Void) {
        backup_builder.BuildReturn();
    } else if (return_type.is_wide()) {
        LiveRegister zero = backup_builder.AllocRegister();
        LiveRegister zero_wide = backup_builder.AllocRegister();
        backup_builder.BuildConstWide(zero, 0);
        backup_builder.BuildReturn(zero, /*is_object=*/false, true);
    } else {
        LiveRegister zero = backup_builder.AllocRegister();
        backup_builder.BuildConst(zero, 0);
        backup_builder.BuildReturn(zero, /*is_object=*/!return_type.is_primitive(), false);
    }
    auto *backup_method = backup_builder.Encode();

    slicer::MemView image{dex_file.CreateImage()};

    jclass target_class = nullptr;

    ScopedLocalRef<jobject> java_dex_file{nullptr};

    if (auto dex_file_class = JNI_FindClass(env, "dalvik/system/DexFile"); dex_file_init_with_cl) {
        java_dex_file = JNI_NewObject(
            env, dex_file_class, dex_file_init_with_cl,
            JNI_NewObjectArray(
                env, 1, JNI_FindClass(env, "java/nio/ByteBuffer"),
                JNI_NewDirectByteBuffer(env, const_cast<void *>(image.ptr()), image.size())),
            nullptr, nullptr);
    } else if (dex_file_init) {
        java_dex_file = JNI_NewObject(
            env, dex_file_class, dex_file_init,
            JNI_NewDirectByteBuffer(env, const_cast<void *>(image.ptr()), image.size()));
    } else {
        void *target =
            mmap(nullptr, image.size(), PROT_WRITE | PROT_READ, MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
        ::memcpy(target, image.ptr(), image.size());
        mprotect(target, image.size(), PROT_READ);
        std::string err_msg;
        const auto *dex = DexFile::OpenMemory(
            reinterpret_cast<const uint8_t *>(target), image.size(),
            generated_source_name.empty() ? "lsplant" : generated_source_name, &err_msg);
        if (!dex) {
            LOGE("Failed to open memory dex: %s", err_msg.data());
        } else {
            java_dex_file = ScopedLocalRef(env, dex ? dex->ToJavaDexFile(env) : nullptr);
        }
    }

    if (auto path_class_loader = JNI_FindClass(env, "dalvik/system/PathClassLoader");
        java_dex_file) {
        auto my_cl = JNI_NewObject(env, path_class_loader, path_class_loader_init,
                                   JNI_NewStringUTF(env, "."), class_loader);
        target_class =
            JNI_Cast<jclass>(
                JNI_CallObjectMethod(env, java_dex_file, load_class,
                                     JNI_NewStringUTF(env, generated_class_name.data()), my_cl))
                .release();
    }

    if (target_class) {
        return {
            target_class,
            JNI_GetStaticFieldID(env, target_class, hooker_field->decl->name->c_str(),
                                 hooker_field->decl->type->descriptor->c_str()),
            JNI_GetStaticMethodID(env, target_class, hook_method->decl->name->c_str(),
                                  hook_method->decl->prototype->Signature().data()),
            JNI_GetStaticMethodID(env, target_class, backup_method->decl->name->c_str(),
                                  backup_method->decl->prototype->Signature().data()),
        };
    }
    return {nullptr, nullptr, nullptr, nullptr};
}

static_assert(std::endian::native == std::endian::little, "Unsupported architecture");

union Trampoline {
public:
    uintptr_t address;
    unsigned count4k : 12;
    unsigned count16k : 14;
};

static_assert(sizeof(Trampoline) == sizeof(uintptr_t), "Unsupported architecture");
static_assert(std::atomic_uintptr_t::is_always_lock_free, "Unsupported architecture");

std::atomic_uintptr_t trampoline_pool{0};
std::atomic_flag trampoline_lock{false};
constexpr size_t kTrampolineSize = __builtin_align_up(trampoline.size(), kPointerSize);
const auto kPageSize = static_cast<size_t>(getpagesize());  // assume
const auto kPageMask = static_cast<uintptr_t>(kPageSize - 1);

SharedHashSet<void *> mmap_regions;
SharedHashSet<void *> dual_regions;

auto [ashmem_device_path, use_memfd] = [] -> std::pair<std::string, bool> {
    if (std::array<char, PROP_VALUE_MAX> prop_value;
        __system_property_get("ro.config.knox", prop_value.data()) > 0) {
        return {};
    }
    if (utsname un{}; GetAndroidApiLevel() >= kSdkQ && uname(&un) == 0) [[likely]] {
        static constexpr uintptr_t kRequiredMajor = 3;
        static constexpr uintptr_t kRequiredMinor = 17;

        char *minor_str = nullptr;
        auto major = std::strtoul(un.release, &minor_str, 10);
        auto minor = minor_str ? std::strtoul(minor_str + 1, nullptr, 10) : 0UL;

        if (major > kRequiredMajor || (major == kRequiredMajor && minor > kRequiredMinor))
            [[likely]] {
            return {{}, true};
        }
    }
    if (auto fd = open("/proc/sys/kernel/random/boot_id", O_RDONLY | O_CLOEXEC, 0); fd >= 0)
        [[likely]] {
        std::array<char, 36> boot_id;
        auto size = read(fd, boot_id.data(), boot_id.size());
        close(fd);
        if (size == boot_id.size()) {
            auto path = "/dev/ashmem"s + std::string{boot_id.data(), boot_id.size()};
            if (access(path.c_str(), F_OK) == 0) [[likely]] {
                return {path, {}};
            }
        }
    }
    return {"/dev/ashmem", {}};
}();

std::pair<void *, void *> CreateDualMapping(int fd) {
    auto reserved_size = kPageSize * 2;
    auto *reserved = static_cast<uint8_t *>(
        mmap(nullptr, reserved_size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (reserved == MAP_FAILED) [[unlikely]] {
        PLOGE("mmap reserved memory");
        return {};
    }

    auto *executable_memory =
        mmap(reserved, kPageSize, PROT_READ | PROT_EXEC, MAP_SHARED | MAP_FIXED, fd, 0);
    auto *writable_memory = mmap(reserved + kPageSize, kPageSize, PROT_READ | PROT_WRITE,
                                 MAP_SHARED | MAP_FIXED, fd, 0);
    if (executable_memory == MAP_FAILED || writable_memory == MAP_FAILED) [[unlikely]] {
        PLOGE("mmap dual mapping");
        munmap(reserved, reserved_size);
        return {};
    }

    dual_regions.emplace(reserved);
    return {executable_memory, writable_memory};
}

void *AllocateMemoryFromMemfd() {
    auto memfd = static_cast<int>(syscall(__NR_memfd_create, "", 0));
    if (memfd < 0) [[unlikely]] {
        PLOGE("create memfd");
        return nullptr;
    }
    if (ftruncate(memfd, kPageSize) < 0) [[unlikely]] {
        PLOGE("truncate memfd");
        close(memfd);
        return nullptr;
    }

    auto [executable_memory, writable_memory] = CreateDualMapping(memfd);
    close(memfd);
    if (!executable_memory || !writable_memory) [[unlikely]] {
        return nullptr;
    }

    LOGV("memfd regions: r-xs = %p, rw-s = %p", executable_memory, writable_memory);
    return executable_memory;
}

void *AllocateMemoryFromAshmem() {
    auto ashmem = open(ashmem_device_path.c_str(), O_RDWR | O_CLOEXEC, 0);
    if (ashmem < 0) [[unlikely]] {
        PLOGE("open ashmem");
        return nullptr;
    }
    if (ioctl(ashmem, ASHMEM_SET_SIZE, kPageSize) < 0) [[unlikely]] {
        PLOGE("truncate ashmem");
        close(ashmem);
        return nullptr;
    }

    auto [executable_memory, writable_memory] = CreateDualMapping(ashmem);
    close(ashmem);
    if (!executable_memory || !writable_memory) [[unlikely]] {
        return nullptr;
    }

    LOGV("ashmem regions: r-xs = %p, rw-s = %p, source = %s", executable_memory, writable_memory,
         ashmem_device_path.c_str());
    return executable_memory;
}

void *AllocateMemory() {
    if (use_memfd) [[likely]] {
        if (auto *memory = AllocateMemoryFromMemfd()) [[likely]] {
            LOGV("memory allocated from memfd: %p", memory);
            return memory;
        }
        use_memfd = false;
    }

    if (!ashmem_device_path.empty()) [[likely]] {
        if (auto *memory = AllocateMemoryFromAshmem()) [[likely]] {
            LOGV("memory allocated from ashmem: %p", memory);
            return memory;
        }
        ashmem_device_path = {};
    }

    auto *memory = mmap(nullptr, kPageSize, PROT_READ | PROT_WRITE | PROT_EXEC,
                        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (memory == MAP_FAILED) [[unlikely]] {
        PLOGE("mmap trampoline");
        return nullptr;
    }
    mmap_regions.emplace(memory);
    LOGV("memory allocated from mmap: %p", memory);
    return memory;
}

void *GenerateTrampolineFor(art::ArtMethod *hook) {
    auto data = trampoline;
    *reinterpret_cast<ArtMethod **>(data.data() + art_method_offset) = hook;

    if (executable_memory_allocator) {
        if (auto *memory = static_cast<char *>(executable_memory_allocator(data))) [[likely]] {
            __builtin___clear_cache(memory, memory + data.size());
            LOGV("memory allocated from user: %p", memory);
            return memory;
        }
    }

    static const size_t kTrampolineNumPerPage = kPageSize / kTrampolineSize;
    unsigned count;
    uintptr_t address;
    while (true) {
        auto tl = Trampoline{.address = trampoline_pool.fetch_add(1, std::memory_order_release)};
        count = kPageSize == 16384 ? tl.count16k : tl.count4k;
        address = tl.address & ~kPageMask;
        if (address == 0 || count >= kTrampolineNumPerPage) {
            if (trampoline_lock.test_and_set(std::memory_order_acq_rel)) {
                trampoline_lock.wait(true, std::memory_order_acquire);
                continue;
            }
            address = reinterpret_cast<uintptr_t>(AllocateMemory());
            if (!address) [[unlikely]] {
                trampoline_lock.clear(std::memory_order_release);
                trampoline_lock.notify_all();
                return nullptr;
            }
            count = 0;
            tl.address = address;
            kPageSize == 16384 ? tl.count16k = count + 1 : tl.count4k = count + 1;
            trampoline_pool.store(tl.address, std::memory_order_release);
            trampoline_lock.clear(std::memory_order_release);
            trampoline_lock.notify_all();
        }
        LOGV("trampoline: count = %u, address = %zx, target = %zx", count, address,
             address + count * kTrampolineSize);
        address = address + count * kTrampolineSize;
        break;
    }
    auto *address_ptr = reinterpret_cast<char *>(address);
    if (dual_regions.contains(__builtin_align_down(address_ptr, kPageSize))) [[likely]] {
        ::memcpy(address_ptr + kPageSize, data.data(), data.size());
    } else {
        ::memcpy(address_ptr, data.data(), data.size());
    }

    __builtin___clear_cache(address_ptr, reinterpret_cast<char *>(address + data.size()));

    return address_ptr;
}

bool DoHook(ArtMethod *target, ArtMethod *hook, ArtMethod *backup) {
    ScopedGCCriticalSection section(art::Thread::Current(), art::gc::kGcCauseDebugger,
                                    art::gc::kCollectorTypeDebugger);
    ScopedSuspendAll suspend("LSPlant Hook", false);
    LOGV("Hooking: target = %s(%p), hook = %s(%p), backup = %s(%p)", target->PrettyMethod().c_str(),
         target, hook->PrettyMethod().c_str(), hook, backup->PrettyMethod().c_str(), backup);

    if (auto *entrypoint = GenerateTrampolineFor(hook); !entrypoint) {
        LOGE("Failed to generate trampoline");
        return false;
        // NOLINTNEXTLINE
    } else {
        LOGV("Generated trampoline %p", entrypoint);

        target->SetNonIntrinsic();

        target->BackupTo(backup);

        target->SetNonCompilable();

        target->SetEntryPoint(entrypoint);

        LOGV("Done hook: target(%p:0x%x) -> %p; backup(%p:0x%x) -> %p; hook(%p:0x%x) -> %p", target,
             target->GetAccessFlags(), target->GetEntryPoint(), backup, backup->GetAccessFlags(),
             backup->GetEntryPoint(), hook, hook->GetAccessFlags(), hook->GetEntryPoint());

        return true;
    }
}

bool DoUnHook(ArtMethod *target, ArtMethod *backup) {
    ScopedGCCriticalSection section(art::Thread::Current(), art::gc::kGcCauseDebugger,
                                    art::gc::kCollectorTypeDebugger);
    ScopedSuspendAll suspend("LSPlant Hook", false);
    LOGV("Unhooking: target = %p, backup = %p", target, backup);
    auto access_flags = target->GetAccessFlags();
    auto *entry_point = target->GetEntryPoint();
    target->CopyFrom(backup);
    target->SetAccessFlags(access_flags);
    if (auto *start = __builtin_align_down(entry_point, kPageSize); executable_memory_recycler &&
                                                                    !mmap_regions.contains(start) &&
                                                                    !dual_regions.contains(start)) {
        executable_memory_recycler(entry_point);
    }
    LOGV("Done unhook: target(%p:0x%x) -> %p; backup(%p:0x%x) -> %p;", target,
         target->GetAccessFlags(), target->GetEntryPoint(), backup, backup->GetAccessFlags(),
         backup->GetEntryPoint());
    return true;
}

std::string GetProxyMethodShorty(JNIEnv *env, jobject proxy_method) {
    const auto return_type = JNI_CallObjectMethod(env, proxy_method, method_get_return_type);
    const auto parameter_types =
        JNI_Cast<jobjectArray>(JNI_CallObjectMethod(env, proxy_method, method_get_parameter_types));
    auto integer_class = JNI_FindClass(env, "java/lang/Integer");
    auto long_class = JNI_FindClass(env, "java/lang/Long");
    auto float_class = JNI_FindClass(env, "java/lang/Float");
    auto double_class = JNI_FindClass(env, "java/lang/Double");
    auto boolean_class = JNI_FindClass(env, "java/lang/Boolean");
    auto byte_class = JNI_FindClass(env, "java/lang/Byte");
    auto char_class = JNI_FindClass(env, "java/lang/Character");
    auto short_class = JNI_FindClass(env, "java/lang/Short");
    auto void_class = JNI_FindClass(env, "java/lang/Void");
    static auto *kIntTypeField =
        JNI_GetStaticFieldID(env, integer_class, "TYPE", "Ljava/lang/Class;");
    static auto *kLongTypeField =
        JNI_GetStaticFieldID(env, long_class, "TYPE", "Ljava/lang/Class;");
    static auto *kFloatTypeField =
        JNI_GetStaticFieldID(env, float_class, "TYPE", "Ljava/lang/Class;");
    static auto *kDoubleTypeField =
        JNI_GetStaticFieldID(env, double_class, "TYPE", "Ljava/lang/Class;");
    static auto *kBooleanTypeField =
        JNI_GetStaticFieldID(env, boolean_class, "TYPE", "Ljava/lang/Class;");
    static auto *kByteTypeField =
        JNI_GetStaticFieldID(env, byte_class, "TYPE", "Ljava/lang/Class;");
    static auto *kCharTypeField =
        JNI_GetStaticFieldID(env, char_class, "TYPE", "Ljava/lang/Class;");
    static auto *kShortTypeField =
        JNI_GetStaticFieldID(env, short_class, "TYPE", "Ljava/lang/Class;");
    static auto *kVoidTypeField =
        JNI_GetStaticFieldID(env, void_class, "TYPE", "Ljava/lang/Class;");

    auto int_type = JNI_GetStaticObjectField(env, integer_class, kIntTypeField);
    auto long_type = JNI_GetStaticObjectField(env, long_class, kLongTypeField);
    auto float_type = JNI_GetStaticObjectField(env, float_class, kFloatTypeField);
    auto double_type = JNI_GetStaticObjectField(env, double_class, kDoubleTypeField);
    auto boolean_type = JNI_GetStaticObjectField(env, boolean_class, kBooleanTypeField);
    auto byte_type = JNI_GetStaticObjectField(env, byte_class, kByteTypeField);
    auto char_type = JNI_GetStaticObjectField(env, char_class, kCharTypeField);
    auto short_type = JNI_GetStaticObjectField(env, short_class, kShortTypeField);
    auto void_type = JNI_GetStaticObjectField(env, void_class, kVoidTypeField);

    std::string out;
    auto type_to_shorty = [&](const ScopedLocalRef<jobject> &type) {
        if (JNI_IsSameObject(env, type, int_type)) return 'I';
        if (JNI_IsSameObject(env, type, long_type)) return 'J';
        if (JNI_IsSameObject(env, type, float_type)) return 'F';
        if (JNI_IsSameObject(env, type, double_type)) return 'D';
        if (JNI_IsSameObject(env, type, boolean_type)) return 'Z';
        if (JNI_IsSameObject(env, type, byte_type)) return 'B';
        if (JNI_IsSameObject(env, type, char_type)) return 'C';
        if (JNI_IsSameObject(env, type, short_type)) return 'S';
        if (JNI_IsSameObject(env, type, void_type)) return 'V';
        return 'L';
    };
    out += type_to_shorty(return_type);
    for (const auto &param : parameter_types) {
        out += type_to_shorty(param);
    }
    return out;
}
}  // namespace

inline namespace v2 {
extern "C++" {

using ::lsplant::IsHooked;

[[maybe_unused]] bool Init(JNIEnv *env, const InitInfo &info) {
    if (!info.inline_hooker || !info.inline_unhooker || !info.art_symbol_resolver ||
        !info.art_symbol_prefix_resolver) {
        LOGE("Invalid init info");
        return false;
    }
    bool static kInit = InitConfig(info) && InitJNI(env) && InitNative(env, info);
    return kInit;
}

[[maybe_unused]] jobject Hook(JNIEnv *env, jobject target_method, jobject hooker_object,
                              jobject callback_method) {
    if (!target_method || !JNI_IsInstanceOf(env, target_method, executable)) {
        LOGE("target method is not an executable");
        return nullptr;
    }
    if (!callback_method || !JNI_IsInstanceOf(env, callback_method, executable)) {
        LOGE("callback method is not an executable");
        return nullptr;
    }

    jmethodID hook_method = nullptr;
    jmethodID backup_method = nullptr;
    jfieldID hooker_field = nullptr;

    auto target_class =
        JNI_Cast<jclass>(JNI_CallObjectMethod(env, target_method, method_get_declaring_class));
    constexpr static uint32_t kAccClassIsProxy = 0x00040000;
    bool is_proxy = JNI_GetIntField(env, target_class, class_access_flags) & kAccClassIsProxy;
    auto *target = ArtMethod::FromReflectedMethod(env, target_method);
    bool is_static = target->IsStatic();

    if (IsHooked(target, true)) {
        LOGW("Skip duplicate hook");
        return nullptr;
    }

    ScopedLocalRef<jclass> built_class{env};
    {
        auto callback_name =
            JNI_Cast<jstring>(JNI_CallObjectMethod(env, callback_method, method_get_name));
        JUTFString callback_method_name(callback_name);
        auto target_name =
            JNI_Cast<jstring>(JNI_CallObjectMethod(env, target_method, method_get_name));
        JUTFString target_method_name(target_name);
        auto callback_class = JNI_Cast<jclass>(
            JNI_CallObjectMethod(env, callback_method, method_get_declaring_class));
        auto callback_class_loader =
            JNI_CallObjectMethod(env, callback_class, class_get_class_loader);
        auto callback_class_name =
            JNI_Cast<jstring>(JNI_CallObjectMethod(env, callback_class, class_get_name));
        JUTFString class_name(callback_class_name);
        if (!JNI_IsInstanceOf(env, hooker_object, callback_class)) {
            LOGE("callback_method is not a method of hooker_object");
            return nullptr;
        }
        std::tie(built_class, hooker_field, hook_method, backup_method) = WrapScope(
            env,
            BuildDex(env, callback_class_loader.get(),
                     __builtin_expect(is_proxy, 0) ? GetProxyMethodShorty(env, target_method)
                                                   : ArtMethod::GetMethodShorty(env, target_method),
                     is_static, target->IsConstructor() ? "constructor" : target_method_name.get(),
                     class_name.get(), callback_method_name.get()));
        if (!built_class || !hooker_field || !hook_method || !backup_method) {
            LOGE("Failed to generate hooker");
            return nullptr;
        }
    }

    auto reflected_hook = JNI_ToReflectedMethod(env, built_class, hook_method, JNI_TRUE);
    auto reflected_backup = JNI_ToReflectedMethod(env, built_class, backup_method, JNI_TRUE);

    JNI_CallVoidMethod(env, reflected_backup, set_accessible, JNI_TRUE);

    auto *hook = ArtMethod::FromReflectedMethod(env, reflected_hook.get());
    auto *backup = ArtMethod::FromReflectedMethod(env, reflected_backup.get());

    JNI_SetStaticObjectField(env, built_class, hooker_field, hooker_object);

    if (DoHook(target, hook, backup)) {
        std::apply(
            [backup_method, target_method_id = env->FromReflectedMethod(target_method)](auto... v) {
                ((*v == target_method_id &&
                  (LOGD("Propagate internal used method because of hook"), *v = backup_method)) ||
                 ...);
            },
            kInternalMethods);
        jobject global_backup = JNI_NewGlobalRef(env, reflected_backup);
        RecordHooked(target, target->GetDeclaringClass()->GetClassDef(), global_backup, backup);
        if (!is_proxy) [[likely]] {
            RecordJitMovement(target, backup);
        } else {
            proxied_backup_methods_.emplace(backup);
        }
        // Always record backup as deoptimized since we dont want its entrypoint to be updated
        // by FixupStaticTrampolines on hooker class
        // Used hook's declaring class here since backup's is no longer the same with hook's
        RecordDeoptimized(hook->GetDeclaringClass()->GetClassDef(), backup);
        return global_backup;
    }

    return nullptr;
}

[[maybe_unused]] bool UnHook(JNIEnv *env, jobject target_method) {
    if (!target_method || !JNI_IsInstanceOf(env, target_method, executable)) {
        LOGE("target method is not an executable");
        return false;
    }
    auto *target = ArtMethod::FromReflectedMethod(env, target_method);
    jobject reflected_backup = nullptr;
    art::ArtMethod *backup = nullptr;
    if (!hooked_methods_.erase_if(target, [&reflected_backup, &backup](const auto &it) {
            std::tie(reflected_backup, backup) = it.second;
            return reflected_backup != nullptr;
        })) {
        LOGE("Unable to unhook a method that is not hooked");
        return false;
    }
    hooked_classes_.erase_if(target->GetDeclaringClass()->GetClassDef(), [&target](auto &it) {
        it.second.erase(target);
        return it.second.empty();
    });
    // Encode before the backup is unregistered: with opaque JNI ids (java-debuggable runtime)
    // this call goes through JniIdManager::EncodeGenericId, which relies on IsBackup().
    auto *backup_method = env->FromReflectedMethod(reflected_backup);
    // FIXME: not atomic, but should be fine
    hooked_methods_.erase(backup);
    proxied_backup_methods_.erase(backup);
    env->DeleteGlobalRef(reflected_backup);
    if (DoUnHook(target, backup)) {
        std::apply(
            [backup_method, target_method_id = env->FromReflectedMethod(target_method)](auto... v) {
                ((*v == backup_method && (LOGD("Propagate internal used method because of unhook"),
                                          *v = target_method_id)) ||
                 ...);
            },
            kInternalMethods);
        return true;
    }
    return false;
}

[[maybe_unused]] bool IsHooked(JNIEnv *env, jobject method) {
    if (!method || !JNI_IsInstanceOf(env, method, executable)) {
        LOGE("method is not an executable");
        return false;
    }
    auto *art_method = ArtMethod::FromReflectedMethod(env, method);
    return IsHooked(art_method);
}

[[maybe_unused]] bool Deoptimize(JNIEnv *env, jobject method) {
    if (!method || !JNI_IsInstanceOf(env, method, executable)) {
        LOGE("method is not an executable");
        return false;
    }
    auto *art_method = ArtMethod::FromReflectedMethod(env, method);
    // record the original but not the backup
    RecordDeoptimized(art_method->GetDeclaringClass()->GetClassDef(), art_method);
    if (auto *backup = IsHooked(art_method); backup) {
        art_method = backup;
    }
    if (!art_method || art_method->IsNative()) {
        return false;
    }
    return ClassLinker::SetEntryPointsToInterpreter(art_method);
}

[[maybe_unused]] void *GetNativeFunction(JNIEnv *env, jobject method) {
    if (!method || !JNI_IsInstanceOf(env, method, executable)) {
        LOGE("method is not an executable");
        return nullptr;
    }
    auto *art_method = ArtMethod::FromReflectedMethod(env, method);
    if (!art_method->IsNative()) {
        LOGE("method is not native");
        return nullptr;
    }
    return art_method->GetData();
}

[[maybe_unused]] bool MakeClassInheritable(JNIEnv *env, jclass target) {
    if (!target) {
        LOGE("target class is null");
        return false;
    }
    const auto constructors =
        JNI_Cast<jobjectArray>(JNI_CallObjectMethod(env, target, class_get_declared_constructors));
    auto access_flags = JNI_GetIntField(env, target, class_access_flags);
    constexpr static jint kAccFinal = 0x0010;
    JNI_SetIntField(env, target, class_access_flags, access_flags & ~kAccFinal);
    for (const auto &constructor : constructors) {
        auto *method = ArtMethod::FromReflectedMethod(env, constructor.get());
        if (method && !method->IsPublic() && !method->IsProtected()) method->SetProtected();
        if (method && method->IsFinal()) method->SetNonFinal();
    }
    return true;
}

[[maybe_unused]] bool MakeDexFileTrusted(JNIEnv *env, jobject cookie) {
    JavaDebuggableGuard guard;
    if (!cookie) return false;
    return DexFile::SetTrusted(env, cookie);
}
}
}  // namespace v2

}  // namespace lsplant
