find_path(MINIAUDIO_INCLUDE_DIRS "miniaudio.h")
find_package(steam-audio CONFIG QUIET)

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

if(steam-audio_FOUND)
    target_link_libraries(StrataAudio PUBLIC unofficial::steam-audio::phonon)
    target_compile_definitions(StrataAudio PUBLIC STRATA_PLUGIN_STEAM_AUDIO=1)
    message(STATUS "[StrataAudio] Optional Plugin Steam Audio (3D Acoustics & HRTF) detected and ENABLED.")
else()
    target_compile_definitions(StrataAudio PUBLIC STRATA_PLUGIN_STEAM_AUDIO=0)
endif()

target_link_libraries(StrataAudio PUBLIC
    StrataCore
    xaudio2.lib
    ole32.lib
)
