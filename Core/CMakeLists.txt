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
