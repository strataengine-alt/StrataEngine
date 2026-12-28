find_package(imgui CONFIG QUIET)

add_executable(StrataEditor WIN32
    src/AppBase.cpp
    src/EditorContext.cpp
    src/EditorMain.cpp
    src/StrataMcpBridge.cpp
    src/EditorUI/panels/AssetBrowserPanel.cpp
    src/EditorUI/panels/ConsolePanel.cpp
    src/EditorUI/panels/InspectorPanel.cpp
    src/EditorUI/panels/ProfilerPanel.cpp
    src/EditorUI/panels/SceneHierarchyPanel.cpp
    src/EditorUI/panels/TimelinePanel.cpp
    src/EditorUI/panels/ViewportPanel.cpp
    resources/StrataEditor.rc
)

target_include_directories(StrataEditor PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(StrataEditor PRIVATE
    StrataCore
    StrataRHI
    StrataAssets
    StrataPhysics
    StrataAudio
    StrataRenderer
    StrataGameplay
    ws2_32
)

if(TARGET imgui::imgui)
    target_link_libraries(StrataEditor PRIVATE imgui::imgui)
else()
    target_include_directories(StrataEditor PRIVATE
        ${CMAKE_SOURCE_DIR}/External/imgui
        ${CMAKE_SOURCE_DIR}/External/imgui/backends
    )
    target_sources(StrataEditor PRIVATE
        ${CMAKE_SOURCE_DIR}/External/imgui/imgui.cpp
        ${CMAKE_SOURCE_DIR}/External/imgui/imgui_draw.cpp
        ${CMAKE_SOURCE_DIR}/External/imgui/imgui_tables.cpp
        ${CMAKE_SOURCE_DIR}/External/imgui/imgui_widgets.cpp
        ${CMAKE_SOURCE_DIR}/External/imgui/backends/imgui_impl_win32.cpp
        ${CMAKE_SOURCE_DIR}/External/imgui/backends/imgui_impl_dx12.cpp
    )
endif()

if (MSVC)
    target_compile_options(StrataEditor PRIVATE /bigobj)
endif()

add_custom_command(TARGET StrataEditor POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_SOURCE_DIR}/Bin"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:StrataEditor>" "${CMAKE_SOURCE_DIR}/Bin/"
    COMMAND powershell -NoProfile -Command "Get-ChildItem -Path '$<TARGET_FILE_DIR:StrataEditor>' -Filter '*.dll' -ErrorAction SilentlyContinue | Copy-Item -Destination '${CMAKE_SOURCE_DIR}/Bin' -Force"
    COMMENT "[StrataEditor] Syncing latest executable and runtime DLLs to Bin/"
)
