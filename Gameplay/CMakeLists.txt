find_package(recastnavigation CONFIG QUIET)

add_library(StrataGameplay STATIC
    src/GameplaySystem.cpp
    src/GameplayWorld.cpp
    src/NodeCodeCompiler.cpp
    src/ScriptManager.cpp
    src/StrataScriptRuntime.cpp
)

target_include_directories(StrataGameplay PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(StrataGameplay PUBLIC
    StrataCore
    StrataPhysics
    StrataAudio
)

if(recastnavigation_FOUND)
    target_link_libraries(StrataGameplay PUBLIC
        RecastNavigation::Recast
        RecastNavigation::Detour
        RecastNavigation::DetourCrowd
    )
    target_compile_definitions(StrataGameplay PUBLIC STRATA_PLUGIN_RECAST=1)
    message(STATUS "[StrataGameplay] Optional Plugin Recast & Detour detected and ENABLED.")
else()
    target_compile_definitions(StrataGameplay PUBLIC STRATA_PLUGIN_RECAST=0)
endif()
