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

add_custom_command(TARGET StrataMCP POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_SOURCE_DIR}/Bin"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:StrataMCP>" "${CMAKE_SOURCE_DIR}/Bin/"
    COMMENT "[StrataMCP] Syncing latest executable to Bin/"
)
