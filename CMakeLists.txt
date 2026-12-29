cmake_minimum_required(VERSION 3.20)
project(AudioKeeper VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

add_library(audiokeeper_core STATIC
    src/core/dsp.cpp
    src/core/config.cpp
    src/core/state_machine.cpp
)
target_include_directories(audiokeeper_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(audiokeeper_core PUBLIC UNICODE _UNICODE NOMINMAX)

if(MSVC)
    target_compile_options(audiokeeper_core PRIVATE
        /W4 /utf-8 /EHsc
        $<$<CONFIG:Release>:/Os /GL /Gy /Gw /DNDEBUG>
    )
endif()

set_source_files_properties(resources/resource.rc PROPERTIES
    OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/audiokeeper.ico;${CMAKE_CURRENT_SOURCE_DIR}/resources/app.manifest"
)

add_executable(AudioKeeper WIN32
    src/main.cpp
    src/win/audio_device_monitor.cpp
    src/win/session_monitor.cpp
    src/win/wasapi_engine.cpp
    src/win/startup_manager.cpp
    src/ui/theme.cpp
    src/ui/tray_icon.cpp
    src/ui/smooth_slider.cpp
    src/ui/fluent_dropdown.cpp
    src/ui/device_list.cpp
    src/ui/main_window.cpp
    resources/resource.rc
)
target_include_directories(AudioKeeper PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(AudioKeeper PRIVATE WIN32_LEAN_AND_MEAN)
target_link_libraries(AudioKeeper PRIVATE
    audiokeeper_core
    ole32
    avrt
    mmdevapi
    dwmapi
    uxtheme
    comctl32
    wtsapi32
    shell32
    shlwapi
    gdi32
    user32
    advapi32
)

if(MSVC)
    target_compile_options(AudioKeeper PRIVATE
        /W4 /utf-8 /EHsc
        $<$<CONFIG:Release>:/Os /GL /Gy /Gw /DNDEBUG>
    )
    target_link_options(AudioKeeper PRIVATE
        /MANIFEST:NO
        $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF>
    )
endif()

enable_testing()
add_executable(audiokeeper_tests
    tests/test_core.cpp
)
target_link_libraries(audiokeeper_tests PRIVATE audiokeeper_core)
if(MSVC)
    target_compile_options(audiokeeper_tests PRIVATE
        /W4 /utf-8 /EHsc
        $<$<CONFIG:Release>:/Os /GL /Gy /Gw /DNDEBUG>
    )
    target_link_options(audiokeeper_tests PRIVATE
        $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF>
    )
endif()

add_test(NAME audiokeeper_core_tests COMMAND audiokeeper_tests)
