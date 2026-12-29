# SAPI5 voice adapter (Windows). Build x86 for 32-bit SAPI applications
# (Balabolka, old readers) and x64 for 64-bit ones; register each with the
# matching regsvr32 (SysWOW64\regsvr32.exe for x86 on 64-bit Windows).

add_library(nikolai_sapi5 SHARED
    nikolai_sapi5.cpp
    nikolai_sapi5.def
)
target_link_libraries(nikolai_sapi5 PRIVATE nikolai_tts ole32 advapi32)
target_compile_definitions(nikolai_sapi5 PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MINGW)
    # self-contained DLL: no libstdc++/libgcc/winpthread DLLs next to it
    target_link_options(nikolai_sapi5 PRIVATE -static -static-libgcc -static-libstdc++ -s -Wl,--enable-stdcall-fixup)
    set_target_properties(nikolai_sapi5 PROPERTIES PREFIX "")
endif()
if(MSVC)
    set_property(TARGET nikolai_sapi5 PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

add_executable(nikolai_sapi5_test sapi5_speak_test.cpp)
target_link_libraries(nikolai_sapi5_test PRIVATE ole32 shell32)
target_compile_definitions(nikolai_sapi5_test PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MINGW)
    target_link_options(nikolai_sapi5_test PRIVATE -static)
endif()
