find_package(imgui CONFIG QUIET)

add_executable(StrataRuntime WIN32
    src/StandaloneMain.cpp
)

target_link_libraries(StrataRuntime PRIVATE
    StrataCore
    StrataRHI
    StrataAssets
    StrataRenderer
    StrataGameplay
)

if(TARGET imgui::imgui)
    target_link_libraries(StrataRuntime PRIVATE imgui::imgui)
else()
    target_include_directories(StrataRuntime PRIVATE
        ${CMAKE_SOURCE_DIR}/External/imgui
        ${CMAKE_SOURCE_DIR}/External/imgui/backends
    )
    target_sources(StrataRuntime PRIVATE
        ${CMAKE_SOURCE_DIR}/External/imgui/imgui.cpp
        ${CMAKE_SOURCE_DIR}/External/imgui/imgui_draw.cpp
        ${CMAKE_SOURCE_DIR}/External/imgui/imgui_tables.cpp
        ${CMAKE_SOURCE_DIR}/External/imgui/imgui_widgets.cpp
        ${CMAKE_SOURCE_DIR}/External/imgui/backends/imgui_impl_win32.cpp
        ${CMAKE_SOURCE_DIR}/External/imgui/backends/imgui_impl_dx12.cpp
    )
endif()

if(MSVC)
    target_compile_options(StrataRuntime PRIVATE /bigobj)
endif()

add_custom_command(TARGET StrataRuntime POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_SOURCE_DIR}/Bin"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:StrataRuntime>" "${CMAKE_SOURCE_DIR}/Bin/"
    COMMAND powershell -NoProfile -Command "Get-ChildItem -Path '$<TARGET_FILE_DIR:StrataRuntime>' -Filter '*.dll' -ErrorAction SilentlyContinue | Copy-Item -Destination '${CMAKE_SOURCE_DIR}/Bin' -Force"
    COMMENT "[StrataRuntime] Syncing latest executable and runtime DLLs to Bin/"
)
