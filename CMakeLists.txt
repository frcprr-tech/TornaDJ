cmake_minimum_required(VERSION 3.22)

project(TornaDJ VERSION 5.0.22 LANGUAGES C CXX)
# «-beta1» mientras es una versión de prueba; vacío en la versión final
set(TORNADJ_VERSION_SUFFIX "")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

# --------------------------------------------------------------------------------------------
# JUCE: usa una copia local (-DJUCE_DIR=/ruta/a/JUCE) o la descarga automáticamente.
# --------------------------------------------------------------------------------------------
set(JUCE_DIR "" CACHE PATH "Ruta a una copia local de JUCE (opcional)")
option(TORNADJ_PATCH_JUCE "Aplicar a JUCE el arreglo de teclas muertas (tildes) de Linux" ON)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/PatchJuce.cmake)
if(JUCE_DIR)
    if(TORNADJ_PATCH_JUCE)
        tornadj_patch_juce(${JUCE_DIR})
    endif()
    tornadj_patch_juce_glyphs(${JUCE_DIR})   # siempre: sin esto el programa puede cerrarse
    tornadj_patch_juce_pipes(${JUCE_DIR})    # siempre: sin esto la ventana puede congelarse
    add_subdirectory(${JUCE_DIR} JUCE)
    set(TORNADJ_JUCE_SRC "${JUCE_DIR}")
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 9.0.5
        GIT_SHALLOW ON)
    FetchContent_GetProperties(JUCE)
    if(NOT juce_POPULATED)
        FetchContent_Populate(JUCE)
        if(TORNADJ_PATCH_JUCE)
            tornadj_patch_juce(${juce_SOURCE_DIR})
        endif()
        tornadj_patch_juce_glyphs(${juce_SOURCE_DIR})
        tornadj_patch_juce_pipes(${juce_SOURCE_DIR})
        add_subdirectory(${juce_SOURCE_DIR} ${juce_BINARY_DIR})
    endif()
    set(TORNADJ_JUCE_SRC "${juce_SOURCE_DIR}")   # JUCE descargado (GitHub Actions, rpmbuild)
endif()

# En sistemas sin las cabeceras de desarrollo de Xrandr/Xinerama/Xcursor/Xcomposite/XInput
# se puede compilar igualmente activando esta opción (se pierde soporte multi-monitor avanzado).
option(TORNADJ_MINIMAL_X11 "Compilar sin extensiones opcionales de X11" OFF)
option(TORNADJ_BUILD_TESTS "Compilar las pruebas del motor" ON)
option(TORNADJ_BUILD_APP "Compilar la aplicación" ON)

# --------------------------------------------------------------------------------------------
# Código común del motor (se comparte entre la aplicación y las pruebas)
# --------------------------------------------------------------------------------------------
set(TORNADJ_ENGINE_SOURCES
    src/engine/Platform.cpp
    src/engine/Analyzer.cpp
    src/engine/ToneEq.cpp
    src/engine/Restore.cpp
    src/engine/AudioEngine.cpp
    src/engine/Deck.cpp
    src/engine/TrackLoader.cpp
    src/engine/TagReader.cpp
    src/engine/StemSeparator.cpp
    src/engine/FFmpeg.cpp
    src/engine/Components.cpp
    src/library/Library.cpp
    src/library/EqCurves.cpp
    src/library/Processed.cpp
    src/library/Repair.cpp
    src/library/Trash.cpp
    src/library/Health.cpp
    src/library/Export.cpp
    src/library/CdRip.cpp
    src/library/WinCd.cpp
    src/library/CdSource.cpp
    src/engine/FFmpegLib.cpp
    src/library/FileNames.cpp
    src/library/LibraryMaint.cpp
    src/party/RequestServer.cpp
    src/party/RequestPage.cpp
    src/engine/Broadcast.cpp
    src/engine/Lyrics.cpp
    src/engine/Pitch.cpp
    src/engine/TimecodePosition.cpp
    src/engine/AppAudio.cpp
    src/engine/Radio.cpp
    src/net/Http.cpp
    src/net/Identify.cpp
    src/library/Import.cpp
    src/voice/VoiceCommands.cpp
    src/voice/VoiceEngine.cpp
    src/midi/ControllerPresets.cpp
    src/midi/MidiMapper.cpp
    src/midi/Hid.cpp
    src/free/FreeMusic.cpp
    src/engine/Structure.cpp
    src/engine/StemExport.cpp
    src/ai/SetPlanner.cpp
    src/ai/AiTools.cpp
    src/party/Remote.cpp
    src/party/RemotePage.cpp
    src/lights/Lights.cpp
    src/sync/Clock.cpp
    src/mix/MixEdit.cpp)

set(TORNADJ_UI_SOURCES
    src/Main.cpp
    src/ui/MainComponent.cpp
    src/ui/ABPlayer.cpp
    src/ui/SoundLabWindow.cpp
    src/ui/RestoreWindow.cpp
    src/ui/TornaLookAndFeel.cpp
    src/ui/DeckView.cpp
    src/ui/MixerView.cpp
    src/ui/WaveformView.cpp
    src/ui/LibraryView.cpp
    src/ui/SettingsWindow.cpp
    src/video/Video.cpp
    src/video/VideoStream.cpp
    src/video/VideoMixer.cpp
    src/video/VideoSources.cpp
    src/video/Cover.cpp
    src/ui/VideoView.cpp
    src/ui/AutomixPanel.cpp
    src/ui/MiniPlayer.cpp
    src/ui/EventPanel.cpp
    src/party/QrCode.cpp
    src/ui/RequestsWindow.cpp
    src/ui/AnnouncerPanel.cpp
    src/ui/EnergyWindow.cpp
    src/ui/KaraokeWindow.cpp
    src/ui/RadioWindow.cpp
    src/ui/ImportWindow.cpp
    src/ui/PluginHost.cpp
    src/ui/VoiceWindow.cpp
    src/ui/Mpris.cpp
    src/ui/IdentifyPanel.cpp
    src/ui/ControllerWindow.cpp
    src/ui/VinylWindow.cpp
    src/ui/AssistantWindow.cpp
    src/ui/AiWindow.cpp
    src/ui/PartyWindows.cpp
    src/ui/SchoolWindow.cpp
    src/ui/MixEditorWindow.cpp
    src/ui/LyricsEditor.cpp
    src/ui/FreeMusicWindow.cpp
    src/ui/MediaMarks.cpp
    src/ui/Workspace.cpp
    src/ui/ViewLayout.cpp
    src/ui/Organize.cpp
    src/ui/MasterEq.cpp
    src/ui/SongPicker.cpp
    src/ui/Converter.cpp
    src/video/Cdg.cpp
    src/ui/JingleStudio.cpp
    src/ui/Fullscreen.cpp
    src/ui/Watchdog.cpp
    src/ui/HealthWindow.cpp
    src/ui/RipWindow.cpp
    src/ui/Theme.cpp)

set(TORNADJ_DEFINES
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_USE_FLAC=1
    JUCE_USE_OGGVORBIS=1
    JUCE_DSOUND=1
    JUCE_WASAPI=1
    JUCE_STRICT_REFCOUNTEDPOINTER=1
    JUCE_PLUGINHOST_VST3=1
    TORNADJ_VERSION="${PROJECT_VERSION}${TORNADJ_VERSION_SUFFIX}")
if(WIN32)
    # Windows: WASAPI / DirectSound / ASIO no (requiere el SDK de Steinberg); complementos VST3
    # JUCE_USE_CDREADER: leer CD de audio (en Linux se usa cdparanoia)
    list(APPEND TORNADJ_DEFINES JUCE_USE_CDREADER=1 JUCE_PLUGINHOST_LV2=0 JUCE_PLUGINHOST_LADSPA=0 NOMINMAX _CRT_SECURE_NO_WARNINGS
         _ALLOW_COMPILER_AND_STL_VERSION_MISMATCH)
    # libwebp de JUCE: estos archivos llevan instrucciones AVX2 / SSE4.1 y eligen en marcha según la CPU
    foreach(_f dsp_dec_avx2 dsp_enc_avx2)
        set_source_files_properties("${TORNADJ_JUCE_SRC}/modules/juce_graphics/juce_graphics_libwebp_${_f}.c" PROPERTIES COMPILE_OPTIONS "-mavx2")
    endforeach()
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        set_source_files_properties("${TORNADJ_JUCE_SRC}/modules/juce_graphics/juce_graphics_Harfbuzz.cpp" PROPERTIES
            COMPILE_OPTIONS "/FI${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/clang-nan.h")
    endif()
    foreach(_f dsp_dec_sse41 dsp_enc_sse41)
        set_source_files_properties("${TORNADJ_JUCE_SRC}/modules/juce_graphics/juce_graphics_libwebp_${_f}.c" PROPERTIES COMPILE_OPTIONS "-msse4.1")
    endforeach()
else()
    list(APPEND TORNADJ_DEFINES JUCE_ALSA=1 JUCE_JACK=1 JUCE_PLUGINHOST_LV2=1 JUCE_PLUGINHOST_LADSPA=1)
endif()

if(TORNADJ_MINIMAL_X11)
    list(APPEND TORNADJ_DEFINES
        JUCE_USE_XRANDR=0 JUCE_USE_XINERAMA=0 JUCE_USE_XRENDER=0
        JUCE_USE_XCURSOR=0 JUCE_USE_XINPUT=0)
endif()

set(TORNADJ_MODULES
    juce::juce_core juce::juce_events juce::juce_data_structures
    juce::juce_audio_basics juce::juce_audio_formats juce::juce_audio_devices
    juce::juce_audio_utils juce::juce_audio_processors
    juce::juce_graphics juce::juce_gui_basics juce::juce_gui_extra juce::juce_dsp juce::juce_opengl)

# --------------------------------------------------------------------------------------------
# Aplicación
# --------------------------------------------------------------------------------------------
if(TORNADJ_BUILD_APP)
# Decodificar con las librerías de FFmpeg dentro de TornaDJ (sin lanzar ffmpeg.exe, que en Windows tarda ~1 s
# por canción). Hacen falta las cabeceras de FFmpeg de la MISMA versión que las librerías que se instalan junto a
# TornaDJ. Sin esta opción (o si en el equipo faltan las librerías) se usa ffmpeg como siempre.
set(TORNADJ_FFMPEG_INCLUDE "" CACHE PATH "Carpeta include de FFmpeg (opcional)")
if(TORNADJ_FFMPEG_INCLUDE)
    set_source_files_properties(src/engine/FFmpegLib.cpp PROPERTIES
        COMPILE_DEFINITIONS TORNADJ_FFMPEG_HEADERS=1
        INCLUDE_DIRECTORIES "${TORNADJ_FFMPEG_INCLUDE}")
endif()

juce_add_gui_app(TornaDJ
    PRODUCT_NAME "TornaDJ"
    COMPANY_NAME "TornaDJ"
    BUNDLE_ID "org.tornadj.app"
    VERSION ${PROJECT_VERSION}
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/resources/icon-512.png"
    ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/resources/icon-64.png")

file(GLOB TORNADJ_MANUAL_FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/manual/manual*")
juce_add_binary_data(TornaDJAssets SOURCES resources/icon-256.png ${TORNADJ_MANUAL_FILES})

target_sources(TornaDJ PRIVATE ${TORNADJ_ENGINE_SOURCES} ${TORNADJ_UI_SOURCES})
target_include_directories(TornaDJ PRIVATE src third_party/ladspa)
target_compile_definitions(TornaDJ PRIVATE ${TORNADJ_DEFINES}
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:TornaDJ,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:TornaDJ,JUCE_VERSION>")
find_package(SQLite3 REQUIRED)
target_link_libraries(TornaDJ PRIVATE TornaDJAssets ${TORNADJ_MODULES} SQLite::SQLite3 ${CMAKE_DL_LIBS}
    juce::juce_recommended_config_flags juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags)
set_target_properties(TornaDJ PROPERTIES OUTPUT_NAME "TornaDJ")
endif()

# --------------------------------------------------------------------------------------------
# Pruebas del motor (aplicación de consola, sin interfaz)
# --------------------------------------------------------------------------------------------
if(TORNADJ_BUILD_TESTS)
    juce_add_console_app(TornaDJTests PRODUCT_NAME "TornaDJTests")
    target_sources(TornaDJTests PRIVATE tests/EngineTests.cpp ${TORNADJ_ENGINE_SOURCES} src/video/VideoSources.cpp src/video/Cdg.cpp)
    target_include_directories(TornaDJTests PRIVATE src)
    target_compile_definitions(TornaDJTests PRIVATE ${TORNADJ_DEFINES} JUCE_USE_XSHM=0)
    target_link_libraries(TornaDJTests PRIVATE SQLite::SQLite3
        juce::juce_core juce::juce_events juce::juce_data_structures
        juce::juce_audio_basics juce::juce_audio_formats juce::juce_audio_devices juce::juce_dsp juce::juce_graphics
        juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
endif()

# --------------------------------------------------------------------------------------------
# Instalación (Linux)
# --------------------------------------------------------------------------------------------
if(TORNADJ_BUILD_APP AND UNIX AND NOT APPLE)
    include(GNUInstallDirs)
    install(PROGRAMS "$<TARGET_FILE:TornaDJ>" DESTINATION ${CMAKE_INSTALL_BINDIR} RENAME tornadj COMPONENT tornadj)
    install(FILES packaging/linux/org.tornadj.TornaDJ.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications COMPONENT tornadj)
    install(FILES packaging/linux/org.tornadj.TornaDJ.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo COMPONENT tornadj)
    install(FILES packaging/linux/70-tornadj-hid.rules DESTINATION lib/udev/rules.d COMPONENT tornadj)
    install(FILES resources/icon.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps RENAME org.tornadj.TornaDJ.svg COMPONENT tornadj)
    foreach(sz 16 24 32 48 64 128 256 512)
        install(FILES resources/icon-${sz}.png
                DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${sz}x${sz}/apps
                RENAME org.tornadj.TornaDJ.png COMPONENT tornadj)
    endforeach()
endif()
