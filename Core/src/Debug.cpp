#include "Core/StrataCompat.hpp"
#include <cstdio>

#if STRATA_PLATFORM_WINDOWS
    #include <Windows.h>
#endif

namespace StrataEngine::Debug {

void AssertFailed(const char* condition, const char* message, const char* file, int line) {
    char buffer[1024];
    std::snprintf(
        buffer, sizeof(buffer),
        "Assertion failed: %s\nMessage: %s\nFile: %s, Line: %d",
        condition ? condition : "",
        message ? message : "",
        file ? file : "",
        line
    );

#if STRATA_PLATFORM_WINDOWS
    MessageBoxA(nullptr, buffer, "Strata Engine - Assertion Failed", MB_OK | MB_ICONERROR);
#else
    std::fprintf(stderr, "%s\n", buffer);
#endif
}

} // namespace StrataEngine::Debug
