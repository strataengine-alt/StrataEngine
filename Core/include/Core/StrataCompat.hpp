#pragma once

#include "Core/Types.hpp"
#include <utility>

#if defined(_MSC_VER)
    #define STRATA_COMPILER_MSVC  1
    #define STRATA_COMPILER_CLANG 0
    #define STRATA_COMPILER_GCC   0
#elif defined(__clang__)
    #define STRATA_COMPILER_MSVC  0
    #define STRATA_COMPILER_CLANG 1
    #define STRATA_COMPILER_GCC   0
#elif defined(__GNUC__)
    #define STRATA_COMPILER_MSVC  0
    #define STRATA_COMPILER_CLANG 0
    #define STRATA_COMPILER_GCC   1
#else
    #error "Unsupported compiler"
#endif

#if defined(STRATA_STATIC)
    #define STRATA_API
#elif STRATA_COMPILER_MSVC
    #ifdef STRATA_BUILD_DLL
        #define STRATA_API __declspec(dllexport)
    #else
        #define STRATA_API __declspec(dllimport)
    #endif
#else
    #define STRATA_API __attribute__((visibility("default")))
#endif

#if STRATA_COMPILER_MSVC
    #define STRATA_FORCEINLINE   __forceinline
    #define STRATA_NOINLINE      __declspec(noinline)
    #define STRATA_DEBUG_BREAK() __debugbreak()
#else
    #define STRATA_FORCEINLINE   inline __attribute__((always_inline))
    #define STRATA_NOINLINE      __attribute__((noinline))
    #define STRATA_DEBUG_BREAK() __builtin_trap()
#endif

#if defined(_DEBUG) || !defined(NDEBUG)
    #define STRATA_DEBUG   1
    #define STRATA_RELEASE 0
#else
    #define STRATA_DEBUG   0
    #define STRATA_RELEASE 1
#endif

namespace StrataEngine {

namespace Debug {
    void AssertFailed(const char* condition, const char* message, const char* file, int line);
}

#if STRATA_DEBUG
    #define STRATA_ASSERT(cond, msg) \
        do { \
            if (!(cond)) { \
                ::StrataEngine::Debug::AssertFailed(#cond, msg, __FILE__, __LINE__); \
                STRATA_DEBUG_BREAK(); \
            } \
        } while (0)
#else
    #define STRATA_ASSERT(cond, msg) ((void)0)
#endif

template<typename F>
class ScopeGuard {
public:
    explicit ScopeGuard(F&& f) : func_(std::forward<F>(f)), active_(true) {}
    ~ScopeGuard() { if (active_) func_(); }

    ScopeGuard(ScopeGuard&& other) noexcept
        : func_(std::move(other.func_)), active_(other.active_) {
        other.active_ = false;
    }

    ScopeGuard(const ScopeGuard&) = delete;
    ScopeGuard& operator=(const ScopeGuard&) = delete;

    void Dismiss() noexcept { active_ = false; }

private:
    F func_;
    bool active_;
};

template<typename F>
ScopeGuard<F> MakeScopeGuard(F&& f) {
    return ScopeGuard<F>(std::forward<F>(f));
}

#define STRATA_CONCAT_IMPL(x, y) x##y
#define STRATA_CONCAT(x, y) STRATA_CONCAT_IMPL(x, y)
#define STRATA_SCOPE_EXIT(lambda) \
    auto STRATA_CONCAT(scope_exit_, __LINE__) = ::StrataEngine::MakeScopeGuard(lambda)

} // namespace StrataEngine
