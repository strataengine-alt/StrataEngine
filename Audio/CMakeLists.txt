find_path(MINIAUDIO_INCLUDE_DIRS "miniaudio.h")

add_library(StrataAudio STATIC
    src/AudioEngine.cpp
    src/DspFilters.cpp
)

target_include_directories(StrataAudio PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

if(MINIAUDIO_INCLUDE_DIRS)
    target_include_directories(StrataAudio PUBLIC ${MINIAUDIO_INCLUDE_DIRS})
    target_compile_definitions(StrataAudio PUBLIC STRATA_HAS_MINIAUDIO=1)
endif()

target_link_libraries(StrataAudio PUBLIC
    StrataCore
    xaudio2.lib
    ole32.lib
)
