cmake_minimum_required(VERSION 3.16)
if(POLICY CMP0091)
    cmake_policy(SET CMP0091 NEW)
endif()
project(nikolai_engine_rebuild LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Sources contain UTF-8 Cyrillic literals (U"..."); MSVC needs /utf-8.
# Use static CRT (/MT) consistently across all libs, CLI, and SAPI5 DLL so there is no LNK2038 mismatch
# and zero external vcruntime DLL dependencies.
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_options(/utf-8)
endif()

add_library(nikolai_rebuild_core STATIC
    core/acoustic_index.cpp
    core/stad_container.cpp
    core/mode_info.cpp
    core/resource_manifest.cpp
    core/alaw_audio.cpp
    core/diphone_synth.cpp
    core/russian_frontend.cpp
    core/pitch_control.cpp
    core/voice_engine.cpp
    core/segment_decoder.cpp
)
target_include_directories(nikolai_rebuild_core PUBLIC core)

add_executable(stad_probe core/stad_probe.cpp)
target_link_libraries(stad_probe PRIVATE nikolai_rebuild_core)

add_executable(engine_probe core/engine_probe.cpp)
target_link_libraries(engine_probe PRIVATE nikolai_rebuild_core)

add_executable(decoder_probe core/decoder_probe.cpp)
target_link_libraries(decoder_probe PRIVATE nikolai_rebuild_core)

add_executable(alaw_probe core/alaw_probe.cpp)
target_link_libraries(alaw_probe PRIVATE nikolai_rebuild_core)

add_executable(phones_probe core/phones_probe.cpp)
target_link_libraries(phones_probe PRIVATE nikolai_rebuild_core)

add_executable(text_probe core/text_probe.cpp)
target_link_libraries(text_probe PRIVATE nikolai_rebuild_core)

# ---- Nikolai TTS: unit DB, Russian front end, prosody, TD-PSOLA ----
add_library(nikolai_tts STATIC
    core/tts/unit_db.cpp
    core/tts/rusvox_morph.cpp
    core/tts/lexicon.cpp
    core/tts/normalizer.cpp
    core/tts/phonetizer.cpp
    core/tts/synth.cpp
    core/tts/nikolai_tts.cpp
)
target_include_directories(nikolai_tts PUBLIC core/tts)
target_link_libraries(nikolai_tts PUBLIC nikolai_rebuild_core)

add_executable(nikolai_tts_cli apps/nikolai_tts_cli.cpp)
target_link_libraries(nikolai_tts_cli PRIVATE nikolai_tts)
if(WIN32)
    target_link_libraries(nikolai_tts_cli PRIVATE shell32)
endif()

# ---- SAPI5 voice (Windows only): adapters/sapi5 ----
if(WIN32)
    add_subdirectory(adapters/sapi5)
endif()
if(MINGW)
    target_link_options(nikolai_tts_cli PRIVATE -static)
endif()
