# OpenAM-VirusClassic: Hardware-Accurate Access Virus Classic Keyboard (OS 4.90) VST3 / AU / CLAP / LV2 / Standalone
cmake_minimum_required(VERSION 3.22)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "")
    if(NOT CMAKE_OSX_ARCHITECTURES)
        set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "")
    endif()
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" PLUGIN_VERSION LIMIT_COUNT 1)
string(STRIP "${PLUGIN_VERSION}" PLUGIN_VERSION)
project(OpenAMVirusClassic VERSION ${PLUGIN_VERSION} LANGUAGES C CXX)

if(WIN32)
    add_compile_definitions(NOMINMAX)
endif()
# Must follow project() so MSVC is defined; allow CLI overrides (e.g. xwin).
if(MSVC AND NOT DEFINED CMAKE_MSVC_RUNTIME_LIBRARY)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(OpenAMSuite)
include(CTest)

# Embed unmodified roms/first_cl_061_release.mid and roms/second_cl_1024.mid cleanly into virusclassic_core
set(BUNDLED_ROM_CPP "${CMAKE_CURRENT_BINARY_DIR}/generated/VirusClassicBundledRomData.cpp")
add_custom_command(
    OUTPUT "${BUNDLED_ROM_CPP}"
    COMMAND "${CMAKE_COMMAND}"
        "-DFIRST_MID=${CMAKE_CURRENT_SOURCE_DIR}/roms/first_cl_061_release.mid"
        "-DSECOND_MID=${CMAKE_CURRENT_SOURCE_DIR}/roms/second_cl_1024.mid"
        "-DOUT_CPP=${BUNDLED_ROM_CPP}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedRomMidi.cmake"
    DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedRomMidi.cmake"
        "${CMAKE_CURRENT_SOURCE_DIR}/roms/first_cl_061_release.mid"
        "${CMAKE_CURRENT_SOURCE_DIR}/roms/second_cl_1024.mid"
    COMMENT "Embedding Virus Classic OS 4.90 Build 061 firmware MIDI files"
    VERBATIM)

add_library(virusclassic_core STATIC
    "${BUNDLED_ROM_CPP}"
    src/hw/VirusClassicRomLoader.cpp
    src/hw/Sab80c535.cpp
    src/hw/Dsp56362Virus.cpp
    src/hw/VirusClassicBoard.cpp
)
set_target_properties(virusclassic_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(virusclassic_core PUBLIC src)
if(MSVC)
    target_compile_definitions(virusclassic_core PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(virusclassic_core PRIVATE
        $<$<NOT:$<CONFIG:Debug>>:/O2>
        $<$<NOT:$<CONFIG:Debug>>:/Oi>
        $<$<NOT:$<CONFIG:Debug>>:/Ot>
        /fp:precise /W3)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(virusclassic_core PRIVATE $<$<NOT:$<CONFIG:Debug>>:/clang:-O3>)
    endif()
else()
    target_compile_options(virusclassic_core PRIVATE
        $<$<NOT:$<CONFIG:Debug>>:-O3>
        -ffp-contract=off -Wall -Wextra -Wshadow)
    target_compile_options(virusclassic_core PUBLIC -iquote "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

option(OPENAMVIRUSCLASSIC_BUILD_TESTS "Build standalone ROM, hardware, and UI tests" ON)
if(OPENAMVIRUSCLASSIC_BUILD_TESTS)
    add_executable(test_virusclassic_rom tests/test_virusclassic_rom.cpp)
    target_link_libraries(test_virusclassic_rom PRIVATE virusclassic_core)
    add_test(NAME test_virusclassic_rom COMMAND test_virusclassic_rom)

    add_executable(test_virusclassic_hw tests/test_virusclassic_hw.cpp)
    target_link_libraries(test_virusclassic_hw PRIVATE virusclassic_core)
    add_test(NAME test_virusclassic_hw COMMAND test_virusclassic_hw)
endif()

option(OPENAMVIRUSCLASSIC_BUILD_PLUGIN "Build JUCE VST3 / AU / CLAP / LV2 / Standalone plugin" ON)
option(OPENAM_VIRUSCLASSIC_TRADEMARK_FREE "Replace panel hardware wordmarks with generic OpenAM labels" OFF)

if(OPENAMVIRUSCLASSIC_BUILD_PLUGIN)
    set(OPENAMVIRUSCLASSIC_JUCE_DIR "" CACHE PATH "Path to local JUCE 8 checkout (empty: FetchContent from GitHub)")
    if(OPENAMVIRUSCLASSIC_JUCE_DIR)
        add_subdirectory("${OPENAMVIRUSCLASSIC_JUCE_DIR}" juce)
    else()
        include(FetchContent)
        FetchContent_Declare(juce
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG 8.0.9
            GIT_SHALLOW TRUE)
        FetchContent_MakeAvailable(juce)
    endif()

    set(VC_FORMATS VST3 Standalone)
    if(APPLE)
        list(APPEND VC_FORMATS AU)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        list(APPEND VC_FORMATS LV2)
    endif()

    juce_add_plugin(OpenAMVirusClassic
        PRODUCT_NAME "OpenAM-VirusClassic"
        COMPANY_NAME "Alan Marcero"
        BUNDLE_ID "com.alanmarcero.openamvirusclassic"
        LV2URI "https://github.com/alanmarcero/OpenAM-VirusClassic"
        PLUGIN_MANUFACTURER_CODE Amrc
        PLUGIN_CODE VCls
        FORMATS ${VC_FORMATS}
        IS_SYNTH TRUE
        NEEDS_MIDI_INPUT TRUE
        NEEDS_MIDI_OUTPUT TRUE
        IS_MIDI_EFFECT FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS TRUE
        COPY_PLUGIN_AFTER_BUILD FALSE
        VST3_CATEGORIES Instrument Synth
        AU_MAIN_TYPE kAudioUnitType_MusicDevice
        ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.png"
        MICROPHONE_PERMISSION_ENABLED TRUE
        MICROPHONE_PERMISSION_TEXT "OpenAM-VirusClassic processes live external audio when using its EXT IN sidechain input.")

    juce_add_binary_data(VirusClassicFonts
        NAMESPACE virusclassicfonts
        HEADER_NAME VirusClassicFonts.h
        SOURCES
            fonts/ArchivoCondensed-Bold.ttf
            fonts/ArchivoSemiCondensed-Bold.ttf
            fonts/JetBrainsMono-Medium.ttf
            fonts/Jost-SemiBold.ttf
            fonts/Michroma-Regular.ttf)
    set_target_properties(VirusClassicFonts PROPERTIES POSITION_INDEPENDENT_CODE ON)

    set(VC_PLUGIN_SOURCES
        src/PluginProcessor.cpp
        src/PluginEditor.cpp
        src/ui/VirusClassicLook.cpp
        src/ui/VirusClassicPanel.cpp
    )

    set(VC_TM_FLAG 0)
    if(OPENAM_VIRUSCLASSIC_TRADEMARK_FREE)
        set(VC_TM_FLAG 1)
    endif()

    target_sources(OpenAMVirusClassic PRIVATE ${VC_PLUGIN_SOURCES})
    target_include_directories(OpenAMVirusClassic PRIVATE src)
    target_compile_definitions(OpenAMVirusClassic PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0
        JUCE_REPORT_APP_USAGE=0
        OPENAM_VIRUSCLASSIC_TRADEMARK_FREE=${VC_TM_FLAG})
    target_link_libraries(OpenAMVirusClassic
        PRIVATE
            virusclassic_core
            VirusClassicFonts
            juce::juce_audio_utils
            juce::juce_gui_extra
            $<$<PLATFORM_ID:Linux>:atomic>
        PUBLIC
            juce::juce_recommended_config_flags)

    openam_configure_audio_drivers(OpenAMVirusClassic)
    openam_attach_low_latency_standalone(OpenAMVirusClassic "${CMAKE_CURRENT_SOURCE_DIR}/src/suite/LowLatencyStandaloneApp.cpp")
    openam_add_clap_target(OpenAMVirusClassic "com.alanmarcero.openamvirusclassic" instrument synthesizer polyphonic stereo)
    openam_sign_macos_bundles(OpenAMVirusClassic)

    option(OPENAMVIRUSCLASSIC_SNAPSHOT "Build OpenAMVirusClassicShot headless screenshot & verify tool" ON)
    if(OPENAMVIRUSCLASSIC_SNAPSHOT)
        juce_add_console_app(OpenAMVirusClassicShot PRODUCT_NAME "OpenAMVirusClassicShot")
        target_sources(OpenAMVirusClassicShot PRIVATE tools/snapshot.cpp ${VC_PLUGIN_SOURCES})
        target_include_directories(OpenAMVirusClassicShot PRIVATE src)
        target_compile_definitions(OpenAMVirusClassicShot PRIVATE
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_DISPLAY_SPLASH_SCREEN=0
            JUCE_REPORT_APP_USAGE=0
            JUCE_STANDALONE_APPLICATION=1
            JucePlugin_Build_Standalone=0
            JUCE_MODAL_LOOPS_PERMITTED=1
            OPENAM_VIRUSCLASSIC_TRADEMARK_FREE=${VC_TM_FLAG})
        target_link_libraries(OpenAMVirusClassicShot PRIVATE
            virusclassic_core
            VirusClassicFonts
            juce::juce_audio_utils
            juce::juce_gui_extra
            $<$<PLATFORM_ID:Linux>:atomic>
            juce::juce_recommended_config_flags)
        add_test(NAME virusclassic_suite_checks COMMAND OpenAMVirusClassicShot --verify-ui)
    endif()

    if(OPENAMVIRUSCLASSIC_BUILD_TESTS)
        juce_add_console_app(test_virusclassic_ui PRODUCT_NAME "test_virusclassic_ui")
        target_sources(test_virusclassic_ui PRIVATE tests/test_virusclassic_ui.cpp ${VC_PLUGIN_SOURCES})
        target_include_directories(test_virusclassic_ui PRIVATE src)
        target_compile_definitions(test_virusclassic_ui PRIVATE
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_DISPLAY_SPLASH_SCREEN=0
            JUCE_REPORT_APP_USAGE=0
            JUCE_STANDALONE_APPLICATION=1
            JucePlugin_Build_Standalone=0
            OPENAM_VIRUSCLASSIC_TRADEMARK_FREE=${VC_TM_FLAG})
        target_link_libraries(test_virusclassic_ui PRIVATE
            virusclassic_core
            VirusClassicFonts
            juce::juce_audio_utils
            juce::juce_gui_extra
            $<$<PLATFORM_ID:Linux>:atomic>
            juce::juce_recommended_config_flags)
        add_test(NAME test_virusclassic_ui COMMAND test_virusclassic_ui)
    endif()
endif()
