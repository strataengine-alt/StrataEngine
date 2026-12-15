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
