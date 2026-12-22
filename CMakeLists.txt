cmake_minimum_required(VERSION 3.20)

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" QUAYBOLT_VERSION)
string(STRIP "${QUAYBOLT_VERSION}" QUAYBOLT_VERSION)
if(NOT QUAYBOLT_VERSION MATCHES "^(0|[1-9][0-9]*)[.](0|[1-9][0-9]*)[.](0|[1-9][0-9]*)$")
    message(FATAL_ERROR "VERSION must contain a single MAJOR.MINOR.PATCH version")
endif()
project(Quaybolt VERSION "${QUAYBOLT_VERSION}" LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "构建类型" FORCE)
endif()

add_compile_options(-Wall -Wextra -Wpedantic)

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Widgets Network)
find_package(CURL REQUIRED)
find_package(ZLIB REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(WEBP REQUIRED IMPORTED_TARGET libwebp)
pkg_check_modules(ZSTD REQUIRED IMPORTED_TARGET libzstd)

# 核心逻辑：目录、配置、启动链、校验、下载。不依赖 Widgets，命令行与界面共用。
add_library(hpatch STATIC third_party/hdiffpatch/patch.c)
set_target_properties(hpatch PROPERTIES AUTOMOC OFF)
target_compile_options(hpatch PRIVATE -Wno-unused-parameter -Wno-unused-but-set-variable -Wno-unused-but-set-parameter)
target_include_directories(hpatch SYSTEM PUBLIC third_party/hdiffpatch)
target_compile_definitions(hpatch PUBLIC _IS_USED_MULTITHREAD=0)

add_library(quaybolt_core STATIC
    src/core/GamePatch.cpp
    src/core/Catalog.cpp
    src/core/Language.cpp
    src/core/Paths.cpp
    src/core/Settings.cpp
    src/core/Launch.cpp
    src/core/WinePrefix.cpp
    src/core/GameProcess.cpp
    src/core/Verify.cpp
    src/core/Download.cpp
    src/core/Components.cpp
    src/core/ComponentRegistry.cpp
    src/core/Library.cpp
    src/core/VersionQuery.cpp
    src/core/VoicePacks.cpp
    src/core/Http.cpp
    src/core/Sophon.cpp
    src/core/GameDownload.cpp
    src/core/UpdateTransaction.cpp
    src/core/ChunkIndex.cpp
)
target_include_directories(quaybolt_core PUBLIC src/core)
target_link_libraries(quaybolt_core PUBLIC Qt6::Core Qt6::Network CURL::libcurl PkgConfig::ZSTD PRIVATE hpatch ZLIB::ZLIB)
set_target_properties(quaybolt_core PROPERTIES AUTOMOC ON)

# 命令行原型与自测工具。
add_executable(quaybolt-cli src/cli/main.cpp)
target_link_libraries(quaybolt-cli PRIVATE quaybolt_core)

add_executable(quaybolt-selftest src/cli/selftest.cpp)
target_link_libraries(quaybolt-selftest PRIVATE quaybolt_core)

# 桌面界面。
add_library(quaybolt_gui STATIC
    src/gui/GameBackdrop.cpp
    src/gui/MainWindow.cpp
    src/gui/LibraryPage.cpp
    src/gui/Theme.cpp
    src/gui/Scenery.cpp
    src/gui/GamePage.cpp
    src/gui/InstallationState.cpp
    src/gui/SettingsPage.cpp
    src/gui/ComponentPage.cpp
    src/gui/TaskPanel.cpp
)
target_include_directories(quaybolt_gui PUBLIC src/gui)
target_link_libraries(quaybolt_gui PUBLIC quaybolt_core Qt6::Widgets PRIVATE PkgConfig::WEBP)
file(GLOB covers CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/covers/*.png")
if(covers)
    qt_add_resources(quaybolt_gui covers PREFIX "/covers" BASE assets/covers FILES ${covers})
endif()
qt_add_resources(quaybolt_gui translations PREFIX "/i18n" BASE i18n
    FILES i18n/quaybolt_en.qm i18n/quaybolt_ja.qm i18n/quaybolt_ko.qm)
qt_add_resources(quaybolt_gui app_icon PREFIX "/icons" BASE packaging FILES packaging/quaybolt.png)
qt_add_resources(quaybolt_gui controls PREFIX "/" BASE src/gui FILES src/gui/chevron.xpm src/gui/chevron-up.xpm)
find_package(Qt6 QUIET COMPONENTS DBus)
if(TARGET Qt6::DBus)
    target_link_libraries(quaybolt_gui PRIVATE Qt6::DBus)
    target_compile_definitions(quaybolt_gui PUBLIC QUAYBOLT_PORTAL)
endif()
add_executable(quaybolt src/gui/main.cpp)
target_link_libraries(quaybolt PRIVATE quaybolt_gui)
target_compile_definitions(quaybolt PRIVATE QUAYBOLT_VERSION="${PROJECT_VERSION}")

include(GNUInstallDirs)
install(TARGETS quaybolt RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES packaging/quaybolt.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES packaging/quaybolt.png
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/512x512/apps)
install(FILES third_party/hdiffpatch/LICENSE DESTINATION ${CMAKE_INSTALL_DOCDIR} RENAME HDiffPatch-LICENSE)
install(FILES LICENSE CHANGELOG.md README.md README.en.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(FILES packaging/quaybolt.png DESTINATION ${CMAKE_INSTALL_DOCDIR}/packaging)
install(DIRECTORY docs/images DESTINATION ${CMAKE_INSTALL_DOCDIR}/docs FILES_MATCHING PATTERN "*.png")

include(CTest)
if(BUILD_TESTING)
    add_executable(quaybolt-prefix-test tests/prefix.cpp)
    target_link_libraries(quaybolt-prefix-test PRIVATE quaybolt_gui)
    add_test(NAME wine-prefix COMMAND quaybolt-prefix-test)
    set_tests_properties(wine-prefix PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QUAYBOLT_OFFLINE_BACKGROUNDS=1" TIMEOUT 15)
    add_executable(quaybolt-uninstall-test tests/uninstall.cpp)
    target_link_libraries(quaybolt-uninstall-test PRIVATE quaybolt_gui)
    add_test(NAME launcher-version COMMAND quaybolt --version)
    set_tests_properties(launcher-version PROPERTIES PASS_REGULAR_EXPRESSION "Quaybolt ${PROJECT_VERSION}")
    add_test(NAME game-uninstall COMMAND quaybolt-uninstall-test)
    set_tests_properties(game-uninstall PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 15)
    add_executable(quaybolt-language-test tests/language.cpp)
    target_link_libraries(quaybolt-language-test PRIVATE quaybolt_gui)
    foreach(lang IN ITEMS zh en ja ko)
        add_test(NAME language-${lang} COMMAND quaybolt-language-test ${lang})
        set_tests_properties(language-${lang} PROPERTIES ENVIRONMENT
            "QT_QPA_PLATFORM=offscreen;QT_QPA_PLATFORMTHEME=generic;LANGUAGE=${lang};LC_ALL=C.UTF-8" TIMEOUT 15)
    endforeach()
    add_executable(quaybolt-patch-test tests/gamepatch.cpp)
    target_link_libraries(quaybolt-patch-test PRIVATE quaybolt_core)
    add_test(NAME game-patch COMMAND quaybolt-patch-test)
    add_test(NAME selftest COMMAND quaybolt-selftest)
    add_executable(quaybolt-components-test tests/components.cpp)
    target_link_libraries(quaybolt-components-test PRIVATE quaybolt_core)
    add_test(NAME component-registry COMMAND quaybolt-components-test)
    add_executable(quaybolt-update-test tests/update.cpp)
    target_link_libraries(quaybolt-update-test PRIVATE quaybolt_core)
    add_test(NAME update-recovery COMMAND quaybolt-update-test)
    set_tests_properties(update-recovery PROPERTIES TIMEOUT 30)
    add_executable(quaybolt-game-stub tests/game-stub.cpp)
    add_test(NAME cli-integration COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli.sh" $<TARGET_FILE:quaybolt-cli> $<TARGET_FILE:quaybolt-game-stub>)
    set_tests_properties(cli-integration PROPERTIES TIMEOUT 35)
    add_test(NAME missing-region COMMAND quaybolt-cli --game hsr --verify)
    set_tests_properties(missing-region PROPERTIES WILL_FAIL TRUE)
    add_executable(quaybolt-appearance-test tests/appearance.cpp)
    target_link_libraries(quaybolt-appearance-test PRIVATE quaybolt_gui)
    if(TARGET Qt6::DBus)
        target_link_libraries(quaybolt-appearance-test PRIVATE Qt6::DBus)
    endif()
    find_program(DBUS_RUN_SESSION dbus-run-session)
    if(TARGET Qt6::DBus AND DBUS_RUN_SESSION)
        add_test(NAME appearance COMMAND ${DBUS_RUN_SESSION} -- $<TARGET_FILE:quaybolt-appearance-test> --isolated-bus)
    else()
        add_test(NAME appearance COMMAND quaybolt-appearance-test)
    endif()
    set_tests_properties(appearance PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1;QT_QPA_PLATFORMTHEME=generic;NO_AT_BRIDGE=1;GTK_USE_PORTAL=0" TIMEOUT 15)
    add_executable(quaybolt-concurrent-test tests/concurrent.cpp)
    target_link_libraries(quaybolt-concurrent-test PRIVATE quaybolt_gui)
    add_test(NAME concurrent-games COMMAND quaybolt-concurrent-test $<TARGET_FILE:quaybolt-game-stub>)
    set_tests_properties(concurrent-games PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QUAYBOLT_OFFLINE_BACKGROUNDS=1" TIMEOUT 20)
    add_executable(quaybolt-maintenance-test tests/maintenance.cpp)
    target_link_libraries(quaybolt-maintenance-test PRIVATE quaybolt_gui)
    add_test(NAME game-maintenance COMMAND quaybolt-maintenance-test)
    set_tests_properties(game-maintenance PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 15)
    add_executable(quaybolt-gui-test tests/gui.cpp)
    target_link_libraries(quaybolt-gui-test PRIVATE quaybolt_gui)
    add_test(NAME component-install-and-close COMMAND quaybolt-gui-test)
    set_tests_properties(component-install-and-close PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 20)
    add_executable(quaybolt-backdrop-test tests/backdrop.cpp)
    target_link_libraries(quaybolt-backdrop-test PRIVATE quaybolt_gui PkgConfig::WEBP)
    add_test(NAME game-backdrop COMMAND quaybolt-backdrop-test)
    set_tests_properties(game-backdrop PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 10)
    set_property(TEST game-backdrop game-uninstall game-maintenance component-install-and-close appearance language-zh language-en language-ja language-ko
        APPEND PROPERTY ENVIRONMENT "QUAYBOLT_OFFLINE_BACKGROUNDS=1")
endif()
