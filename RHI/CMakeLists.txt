find_package(Vulkan QUIET)
find_package(basisu CONFIG QUIET)
find_package(slang CONFIG QUIET)
find_package(OpenXR CONFIG QUIET)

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

if(basisu_FOUND)
    target_link_libraries(StrataRHI PUBLIC basisu::basisu_encoder)
    target_compile_definitions(StrataRHI PUBLIC STRATA_HAS_BASISU=1)
    message(STATUS "[StrataRHI] Basis Universal / KTX2 detected: native supercompressed texture transcoding ENABLED.")
else()
    target_compile_definitions(StrataRHI PUBLIC STRATA_HAS_BASISU=0)
endif()

if(slang_FOUND)
    target_link_libraries(StrataRHI PUBLIC slang::slang)
    target_compile_definitions(StrataRHI PUBLIC STRATA_HAS_SLANG=1)
    message(STATUS "[StrataRHI] Slang Shader Compiler detected: cross-API DXIL/SPIR-V/WGSL/MSL compilation ENABLED.")
else()
    target_compile_definitions(StrataRHI PUBLIC STRATA_HAS_SLANG=0)
endif()

if(OpenXR_FOUND)
    target_link_libraries(StrataRHI PUBLIC OpenXR::headers OpenXR::openxr_loader)
    target_compile_definitions(StrataRHI PUBLIC STRATA_PLUGIN_OPENXR=1)
    message(STATUS "[StrataRHI] Optional Plugin OpenXR SDK (Meta Quest / VR) detected and ENABLED.")
else()
    target_compile_definitions(StrataRHI PUBLIC STRATA_PLUGIN_OPENXR=0)
endif()

if(Vulkan_FOUND)
    target_link_libraries(StrataRHI PUBLIC Vulkan::Vulkan)
    target_compile_definitions(StrataRHI PUBLIC STRATA_HAS_VULKAN=1)
    message(STATUS "[StrataRHI] Vulkan SDK detected: native Vulkan 1.3 backend ENABLED.")
else()
    target_compile_definitions(StrataRHI PUBLIC STRATA_HAS_VULKAN=0)
    message(STATUS "[StrataRHI] Vulkan SDK not found: compiling with DX12 active and Vulkan 1.3 ready on SDK install.")
endif()
