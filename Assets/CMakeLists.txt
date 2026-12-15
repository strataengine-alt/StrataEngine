find_path(CGLTF_INCLUDE_DIRS "cgltf.h" REQUIRED)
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

if(assimp_FOUND)
    target_link_libraries(StrataAssets PRIVATE assimp::assimp)
    target_compile_definitions(StrataAssets PRIVATE STRATA_HAS_ASSIMP=1)
endif()
