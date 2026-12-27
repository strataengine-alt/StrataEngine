add_executable(StrataMCP
    main.cpp
)

target_link_libraries(StrataMCP PRIVATE
    StrataBuildOptions
    nlohmann_json::nlohmann_json
)

if(WIN32)
    target_link_libraries(StrataMCP PRIVATE ws2_32)
endif()
