find_package(Vulkan QUIET)

add_library(StrataRHI STATIC
    src/Device.cpp
    src/SwapChain.cpp
    src/DX12Backend.cpp
    src/VulkanBackend.cpp
)

target_include_directories(StrataRHI PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(StrataRHI PUBLIC
    StrataCore
    d3d12.lib
    dxgi.lib
    dxguid.lib
    d3dcompiler.lib
)

if(Vulkan_FOUND)
    target_link_libraries(StrataRHI PUBLIC Vulkan::Vulkan)
    target_compile_definitions(StrataRHI PUBLIC STRATA_HAS_VULKAN=1)
    message(STATUS "[StrataRHI] Vulkan SDK detected: native Vulkan 1.3 backend ENABLED.")
else()
    target_compile_definitions(StrataRHI PUBLIC STRATA_HAS_VULKAN=0)
    message(STATUS "[StrataRHI] Vulkan SDK not found: compiling with DX12 active and Vulkan 1.3 ready on SDK install.")
endif()
