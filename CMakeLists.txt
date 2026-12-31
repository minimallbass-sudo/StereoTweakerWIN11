cmake_minimum_required(VERSION 3.21)
project(Win11Tweaker VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)

set(SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}")

qt_add_executable(Win11Tweaker
    WIN32
    "${SRC_DIR}/main.cpp"
    "${SRC_DIR}/WinVersionInfo.h"
    "${SRC_DIR}/WinVersionInfo.cpp"
    "${SRC_DIR}/Win11Backdrop.h"
    "${SRC_DIR}/Win11UiKit.h"
    "${SRC_DIR}/SystemTweaks.h"
    "${SRC_DIR}/SystemTweaks.cpp"
    "${SRC_DIR}/LogonImageTweaker.h"
    "${SRC_DIR}/LogonImageTweaker.cpp"
    "${SRC_DIR}/ContextMenuEditor.h"
    "${SRC_DIR}/ContextMenuEditor.cpp"
    "${SRC_DIR}/ContextMenuPresets.h"
    "${SRC_DIR}/ContextMenuPresets.cpp"
    "${SRC_DIR}/ContextMenuPreviewWidget.h"
    "${SRC_DIR}/ContextMenuPreviewWidget.cpp"
    "${SRC_DIR}/ContextMenuSandboxWidget.h"
    "${SRC_DIR}/ContextMenuSandboxWidget.cpp"
    "${SRC_DIR}/BuiltinAppsManager.h"
    "${SRC_DIR}/BuiltinAppsManager.cpp"
    "${SRC_DIR}/UpdatesManager.h"
    "${SRC_DIR}/UpdatesManager.cpp"
    "${SRC_DIR}/RecommendedSoftware.h"
    "${SRC_DIR}/RecommendedSoftware.cpp"
    "${SRC_DIR}/AppUninstaller.h"
    "${SRC_DIR}/AppUninstaller.cpp"
    "${SRC_DIR}/AppCatalogView.h"
    "${SRC_DIR}/AppCatalogView.cpp"
    "${SRC_DIR}/StartupManager.h"
    "${SRC_DIR}/StartupManager.cpp"
    "${SRC_DIR}/ServicesManager.h"
    "${SRC_DIR}/ServicesManager.cpp"
    "${SRC_DIR}/SystemCleaner.h"
    "${SRC_DIR}/SystemCleaner.cpp"
    "${SRC_DIR}/SystemRestoreManager.h"
    "${SRC_DIR}/SystemRestoreManager.cpp"
    "${SRC_DIR}/StereoOptimaizerEngine.h"
    "${SRC_DIR}/StereoOptimaizerEngine.cpp"
    "${SRC_DIR}/ProcessManager.h"
    "${SRC_DIR}/ProcessManager.cpp"
    "${SRC_DIR}/ResourceWaveGraphWidget.h"
    "${SRC_DIR}/ResourceWaveGraphWidget.cpp"
    "${SRC_DIR}/Win11PerformanceWidget.h"
    "${SRC_DIR}/Win11PerformanceWidget.cpp"
    "${SRC_DIR}/AiAssistant.h"
    "${SRC_DIR}/AiAssistant.cpp"
    "${SRC_DIR}/StereoChatStore.h"
    "${SRC_DIR}/StereoChatStore.cpp"
    "${SRC_DIR}/HermesAgentBridge.h"
    "${SRC_DIR}/HermesAgentBridge.cpp"
    "${SRC_DIR}/AntigravityBridge.h"
    "${SRC_DIR}/AntigravityBridge.cpp"
    "${SRC_DIR}/StereoTts.h"
    "${SRC_DIR}/StereoTts.cpp"
    "${SRC_DIR}/StereoAiWidget.h"
    "${SRC_DIR}/StereoAiWidget.cpp"
    "${SRC_DIR}/StereoQuickLook.h"
    "${SRC_DIR}/StereoQuickLook.cpp"
    "${SRC_DIR}/CleanupOrbWidget.h"
    "${SRC_DIR}/CleanupOrbWidget.cpp"
    "${SRC_DIR}/AppLogger.h"
    "${SRC_DIR}/AppLogger.cpp"
    "${SRC_DIR}/AppUpdater.h"
    "${SRC_DIR}/AppUpdater.cpp"
    "${SRC_DIR}/AppI18n.h"
    "${SRC_DIR}/AppI18n.cpp"
    "${SRC_DIR}/SelectionTranslator.h"
    "${SRC_DIR}/SelectionTranslator.cpp"
    "${SRC_DIR}/StereoSwitcher.h"
    "${SRC_DIR}/StereoSwitcher.cpp"
    "${SRC_DIR}/StereoSwitcherWidget.h"
    "${SRC_DIR}/StereoSwitcherWidget.cpp"
    "${SRC_DIR}/PillExpandButton.h"
    "${SRC_DIR}/PillExpandButton.cpp"
    "${SRC_DIR}/StereoTalkEngine.h"
    "${SRC_DIR}/StereoTalkEngine.cpp"
    "${SRC_DIR}/StereoTalkWidget.h"
    "${SRC_DIR}/StereoTalkWidget.cpp"
    "${SRC_DIR}/WindhawkBridge.h"
    "${SRC_DIR}/WindhawkBridge.cpp"
    "${SRC_DIR}/WindhawkSourceParser.h"
    "${SRC_DIR}/WindhawkSourceParser.cpp"
    "${SRC_DIR}/WindhawkModSandboxWidget.h"
    "${SRC_DIR}/WindhawkModSandboxWidget.cpp"
    "${SRC_DIR}/NativeModEngine.h"
    "${SRC_DIR}/NativeModEngine.cpp"
    "${SRC_DIR}/StereoTreeWidget.h"
    "${SRC_DIR}/StereoTreeWidget.cpp"
    "${SRC_DIR}/StereoPartitionTools.h"
    "${SRC_DIR}/StereoPartitionTools.cpp"
    "${SRC_DIR}/StereoDiskHealthWidget.h"
    "${SRC_DIR}/StereoDiskHealthWidget.cpp"
    "${SRC_DIR}/MainWindow.h"
    "${SRC_DIR}/MainWindow.cpp"
    "${SRC_DIR}/app.manifest"
)

if(MINGW)
    set(MANIFEST_RC "${CMAKE_CURRENT_BINARY_DIR}/app_manifest.rc")
    file(WRITE "${MANIFEST_RC}"
        "1 24 \"${SRC_DIR}/app.manifest\"\n"
        "IDI_ICON1 ICON \"${SRC_DIR}/assets/app.ico\"\n"
        "202 RCDATA \"${SRC_DIR}/assets/i18n/en.json\"\n"
        "1 VERSIONINFO\n"
        "FILEVERSION 1,6,50,0\n"
        "PRODUCTVERSION 1,6,50,0\n"
        "BEGIN\n"
        "  BLOCK \"StringFileInfo\"\n"
        "  BEGIN\n"
        "    BLOCK \"041904B0\"\n"
        "    BEGIN\n"
        "      VALUE \"CompanyName\", \"StereoTipLab\\0\"\n"
        "      VALUE \"FileDescription\", \"StereoTweaker Win2027\\0\"\n"
        "      VALUE \"FileVersion\", \"1.6.50.0\\0\"\n"
        "      VALUE \"InternalName\", \"StereoTweakerWin11\\0\"\n"
        "      VALUE \"LegalCopyright\", \"Copyright (C) 2026 StereoTipLab\\0\"\n"
        "      VALUE \"OriginalFilename\", \"StereoTweakerWin2027.exe\\0\"\n"
        "      VALUE \"ProductName\", \"StereoTweaker Win2027\\0\"\n"
        "      VALUE \"ProductVersion\", \"1.6.50\\0\"\n"
        "    END\n"
        "  END\n"
        "  BLOCK \"VarFileInfo\"\n"
        "  BEGIN\n"
        "    VALUE \"Translation\", 0x0419, 1200\n"
        "  END\n"
        "END\n"
    )
    target_sources(Win11Tweaker PRIVATE "${MANIFEST_RC}")
endif()

if(EXISTS "${SRC_DIR}/assets/app.ico")
    file(COPY "${SRC_DIR}/assets/app.ico" "${SRC_DIR}/assets/app.png"
         DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/assets")
endif()
if(EXISTS "${SRC_DIR}/assets/sounds")
    file(COPY "${SRC_DIR}/assets/sounds"
         DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/assets")
endif()
if(EXISTS "${SRC_DIR}/assets/i18n")
    file(COPY "${SRC_DIR}/assets/i18n"
         DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/assets")
endif()

target_link_libraries(Win11Tweaker PRIVATE
    Qt6::Widgets
    dwmapi
    advapi32
    shell32
    shlwapi
    user32
    ole32
    oleaut32
    uuid
    psapi
    dxgi
    dnsapi
    iphlpapi
    winhttp
    winmm
)

set_target_properties(Win11Tweaker PROPERTIES OUTPUT_NAME "StereoTweakerWin2027")

set(MODS_OUTPUT_DIR "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/mods")
if(NOT CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    set(MODS_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/mods")
endif()

add_library(ModTaskbarScrollVolume SHARED
    "${SRC_DIR}/mods/ModTaskbarScrollVolume.cpp"
)
set_target_properties(ModTaskbarScrollVolume PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "${MODS_OUTPUT_DIR}"
    RUNTIME_OUTPUT_DIRECTORY "${MODS_OUTPUT_DIR}"
)
target_link_libraries(ModTaskbarScrollVolume PRIVATE user32 winmm)

# Футуристичный установщик StereoTipLab (StereoTweakerSetup.exe)
qt_add_executable(StereoTweakerSetup
    WIN32
    "${SRC_DIR}/installer/StereoTweakerSetup.cpp"
    "${SRC_DIR}/PillExpandButton.h"
    "${SRC_DIR}/PillExpandButton.cpp"
    "${SRC_DIR}/ResourceWaveGraphWidget.h"
    "${SRC_DIR}/ResourceWaveGraphWidget.cpp"
    "${SRC_DIR}/StereoTalkEngine.h"
    "${SRC_DIR}/StereoTalkEngine.cpp"
    "${SRC_DIR}/AiAssistant.h"
    "${SRC_DIR}/AiAssistant.cpp"
    "${SRC_DIR}/ProcessManager.h"
    "${SRC_DIR}/ProcessManager.cpp"
    "${SRC_DIR}/SystemCleaner.h"
    "${SRC_DIR}/SystemCleaner.cpp"
    "${SRC_DIR}/WinVersionInfo.h"
    "${SRC_DIR}/WinVersionInfo.cpp"
    "${SRC_DIR}/AppI18n.h"
    "${SRC_DIR}/AppI18n.cpp"
)
if(MINGW)
    target_sources(StereoTweakerSetup PRIVATE "${MANIFEST_RC}")
endif()
target_include_directories(StereoTweakerSetup PRIVATE "${SRC_DIR}")
target_link_libraries(StereoTweakerSetup PRIVATE
    Qt6::Widgets
    dwmapi
    shell32
    ole32
    oleaut32
    uuid
    winmm
    winhttp
    psapi
    dxgi
    advapi32
    user32
    dnsapi
)