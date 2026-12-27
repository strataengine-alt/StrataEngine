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
