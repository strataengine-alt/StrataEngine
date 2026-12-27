add_library(StrataRenderer STATIC
    src/ClusteredLighting.cpp
    src/CWBVHBuilder.cpp
    src/RenderGraph.cpp
    src/Renderer.cpp
    src/ShadowCache.cpp
    src/StrataBake.cpp
    src/WorldPartition.cpp
)

target_include_directories(StrataRenderer PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(StrataRenderer PUBLIC
    StrataCore
    StrataRHI
)

if(EXISTS "${CMAKE_SOURCE_DIR}/External/Effekseer/CMakeLists.txt" AND EXISTS "${CMAKE_SOURCE_DIR}/External/Effekseer/Dev/Cpp/3rdParty/LLGI/CMakeLists.txt")
    set(USE_MSVC_RUNTIME_LIBRARY_DLL ON CACHE BOOL "" FORCE)
    set(BUILD_DX12 ON CACHE BOOL "" FORCE)
    set(BUILD_DX9 OFF CACHE BOOL "" FORCE)
    set(BUILD_DX11 OFF CACHE BOOL "" FORCE)
    set(BUILD_GL OFF CACHE BOOL "" FORCE)
    set(BUILD_VULKAN OFF CACHE BOOL "" FORCE)
    set(BUILD_METAL OFF CACHE BOOL "" FORCE)
    set(BUILD_WEBGPU OFF CACHE BOOL "" FORCE)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BUILD_TOOLS OFF CACHE BOOL "" FORCE)
    set(BUILD_TEST OFF CACHE BOOL "" FORCE)
    set(BUILD_VIEWER OFF CACHE BOOL "" FORCE)
    set(BUILD_EDITOR OFF CACHE BOOL "" FORCE)
    set(NETWORK_ENABLED OFF CACHE BOOL "" FORCE)
    set(USE_XAUDIO2 OFF CACHE BOOL "" FORCE)
    set(USE_DSOUND OFF CACHE BOOL "" FORCE)
    set(USE_OPENAL OFF CACHE BOOL "" FORCE)
    set(USE_OSM OFF CACHE BOOL "" FORCE)
    add_subdirectory("${CMAKE_SOURCE_DIR}/External/Effekseer" "${CMAKE_BINARY_DIR}/External/Effekseer" EXCLUDE_FROM_ALL)
    target_link_libraries(StrataRenderer PUBLIC EffekseerRendererDX12)
    target_compile_definitions(StrataRenderer PUBLIC STRATA_HAS_EFFEKSEER=1)
    message(STATUS "[StrataRenderer] Effekseer DX12 VFX Runtime detected and ENABLED.")
else()
    target_compile_definitions(StrataRenderer PUBLIC STRATA_HAS_EFFEKSEER=0)
endif()

if(EXISTS "${CMAKE_SOURCE_DIR}/External/tinybvh/tiny_bvh.h")
    target_include_directories(StrataRenderer PUBLIC "${CMAKE_SOURCE_DIR}/External/tinybvh")
    target_compile_definitions(StrataRenderer PUBLIC STRATA_PLUGIN_TINYBVH=1)
    message(STATUS "[StrataRenderer] Optional Plugin tinybvh detected and ENABLED.")
else()
    target_compile_definitions(StrataRenderer PUBLIC STRATA_PLUGIN_TINYBVH=0)
endif()
