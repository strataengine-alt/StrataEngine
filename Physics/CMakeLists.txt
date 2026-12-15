add_library(StrataPhysics STATIC
    src/JoltPhysicsBackend.cpp
)

target_include_directories(StrataPhysics PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(StrataPhysics PUBLIC
    StrataCore
    StrataRHI
    Jolt::Jolt
)
