find_package(manifold CONFIG QUIET)
find_package(earcut_hpp CONFIG QUIET)

add_library(StrataCore STATIC
    src/Debug.cpp
    src/Input.cpp
    src/JobSystem.cpp
)

target_include_directories(StrataCore PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(StrataCore PUBLIC
    StrataBuildOptions
    EnTT::EnTT
    nlohmann_json::nlohmann_json
)

if(manifold_FOUND)
    target_link_libraries(StrataCore PUBLIC manifold::manifold)
    target_compile_definitions(StrataCore PUBLIC STRATA_HAS_MANIFOLD=1)
    message(STATUS "[StrataCore] Manifold CSG detected: 3D Mesh Boolean nodes ENABLED.")
else()
    target_compile_definitions(StrataCore PUBLIC STRATA_HAS_MANIFOLD=0)
endif()

if(earcut_hpp_FOUND)
    target_link_libraries(StrataCore PUBLIC earcut_hpp::earcut_hpp)
    target_compile_definitions(StrataCore PUBLIC STRATA_HAS_EARCUT=1)
    message(STATUS "[StrataCore] earcut.hpp detected: 2D Polygon Fill triangulation ENABLED.")
else()
    target_compile_definitions(StrataCore PUBLIC STRATA_HAS_EARCUT=0)
endif()

if(EXISTS "${CMAKE_SOURCE_DIR}/External/ozz-animation/CMakeLists.txt")
    set(ozz_build_tools OFF CACHE BOOL "" FORCE)
    set(ozz_build_samples OFF CACHE BOOL "" FORCE)
    set(ozz_build_tests OFF CACHE BOOL "" FORCE)
    set(ozz_build_howtos OFF CACHE BOOL "" FORCE)
    set(ozz_build_gltf OFF CACHE BOOL "" FORCE)
    set(ozz_build_fbx OFF CACHE BOOL "" FORCE)
    set(ozz_build_msvc_rt_dll ON CACHE BOOL "" FORCE)
    add_subdirectory("${CMAKE_SOURCE_DIR}/External/ozz-animation" "${CMAKE_BINARY_DIR}/External/ozz-animation" EXCLUDE_FROM_ALL)
    target_link_libraries(StrataCore PUBLIC ozz_animation ozz_base)
    target_compile_definitions(StrataCore PUBLIC STRATA_HAS_OZZ=1)
endif()
