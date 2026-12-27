find_path(CGLTF_INCLUDE_DIRS "cgltf.h" REQUIRED)
find_package(meshoptimizer CONFIG QUIET)
find_package(assimp CONFIG QUIET)

add_library(StrataAssets STATIC
    src/GltfImporter.cpp
    src/SceneSerializer.cpp
)

target_include_directories(StrataAssets PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_include_directories(StrataAssets PRIVATE
    ${CGLTF_INCLUDE_DIRS}
)

target_link_libraries(StrataAssets PUBLIC
    StrataCore
    StrataRHI
    nlohmann_json::nlohmann_json
)

if(EXISTS "${CMAKE_SOURCE_DIR}/External/ufbx/ufbx.c")
    add_library(ufbx STATIC "${CMAKE_SOURCE_DIR}/External/ufbx/ufbx.c")
    target_include_directories(ufbx PUBLIC "${CMAKE_SOURCE_DIR}/External/ufbx")
    if(MSVC)
        target_compile_options(ufbx PRIVATE /W0)
    endif()
    target_link_libraries(StrataAssets PUBLIC ufbx)
    target_compile_definitions(StrataAssets PUBLIC STRATA_HAS_UFBX=1)
endif()

if(meshoptimizer_FOUND)
    target_link_libraries(StrataAssets PUBLIC meshoptimizer::meshoptimizer)
    target_compile_definitions(StrataAssets PUBLIC STRATA_HAS_MESHOPTIMIZER=1)
endif()

if(assimp_FOUND)
    target_link_libraries(StrataAssets PRIVATE assimp::assimp)
    target_compile_definitions(StrataAssets PRIVATE STRATA_HAS_ASSIMP=1)
endif()
