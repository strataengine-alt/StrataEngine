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
