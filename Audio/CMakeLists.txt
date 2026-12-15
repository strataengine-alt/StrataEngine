add_library(StrataAudio STATIC
    src/AudioEngine.cpp
    src/DspFilters.cpp
)

target_include_directories(StrataAudio PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(StrataAudio PUBLIC
    StrataCore
    xaudio2.lib
    ole32.lib
)
