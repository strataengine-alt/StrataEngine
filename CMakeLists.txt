cmake_minimum_required(VERSION 3.25)
project(StrataEngine VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Dependencias externas (vcpkg)
find_package(EnTT CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(Jolt CONFIG REQUIRED)

# Opciones globales compartidas por todos los módulos
add_library(StrataBuildOptions INTERFACE)
target_compile_features(StrataBuildOptions INTERFACE cxx_std_20)

if(MSVC)
    target_compile_options(StrataBuildOptions INTERFACE
        /W4
        /permissive-
        /Zc:__cplusplus
        /MP
    )
    target_compile_definitions(StrataBuildOptions INTERFACE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
        STRATA_STATIC
        _CRT_SECURE_NO_WARNINGS
        STRATA_SOURCE_ROOT="${CMAKE_SOURCE_DIR}"
    )
endif()

# Módulos en orden topológico (sin ciclos)
add_subdirectory(Core)
add_subdirectory(RHI)
add_subdirectory(Assets)
add_subdirectory(Physics)
add_subdirectory(Audio)
add_subdirectory(Renderer)
add_subdirectory(Gameplay)
add_subdirectory(Editor)
add_subdirectory(Runtime)
add_subdirectory(Tools/StrataMCP)
