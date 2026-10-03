cmake_minimum_required(VERSION 3.24)

project(SSDWarden VERSION 0.1.0 LANGUAGES CXX RC)

if(NOT WIN32)
    message(FATAL_ERROR "SSDWarden targets Windows 10/11 and WinPE x64 only.")
endif()

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "SSDWarden must be built as x64.")
endif()

option(SSDW_BUILD_TESTS "Build read-only parser and database tests" ON)

set(SSDW_CORE_SOURCES
    src/common/Models.cpp
    src/common/Text.cpp
    src/endurance/EnduranceDatabase.cpp
    src/endurance/EnduranceMatcher.cpp
    src/ata/AtaIdentify.cpp
    src/ata/AtaSmart.cpp
    src/nvme/NvmeIdentify.cpp
    src/nvme/NvmeHealth.cpp
    src/nvme/NvmeSanitizeStatus.cpp
)

add_library(ssdw_core STATIC ${SSDW_CORE_SOURCES})
target_include_directories(ssdw_core PUBLIC src)
target_compile_features(ssdw_core PUBLIC cxx_std_20)
target_compile_definitions(ssdw_core PUBLIC
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _WIN32_WINNT=0x0A00
)
if(MSVC)
    target_compile_options(ssdw_core PRIVATE /W4 /permissive- /utf-8 /EHsc)
else()
    target_compile_options(ssdw_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

set(SSDW_WINDOWS_SOURCES
    src/common/DeviceEnumerator.cpp
    src/common/WinStorageUtils.cpp
    src/ata/AtaDevice.cpp
    src/nvme/NvmeDevice.cpp
    src/logging/Logger.cpp
)

add_library(ssdw_windows STATIC ${SSDW_WINDOWS_SOURCES})
target_include_directories(ssdw_windows PUBLIC src)
target_link_libraries(ssdw_windows PUBLIC ssdw_core)
target_compile_features(ssdw_windows PUBLIC cxx_std_20)
target_compile_definitions(ssdw_windows PUBLIC
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _WIN32_WINNT=0x0A00
    SSDW_SAFE_TEST_MODE=1
)
if(MSVC)
    target_compile_options(ssdw_windows PRIVATE /W4 /permissive- /utf-8 /EHsc)
else()
    target_compile_options(ssdw_windows PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(SSDWarden WIN32
    src/app/Main.cpp
    src/app/MainWindow.cpp
    resources/SSDWarden.rc
)
target_link_libraries(SSDWarden PRIVATE ssdw_windows comctl32 shell32 advapi32)
target_compile_features(SSDWarden PRIVATE cxx_std_20)
target_compile_definitions(SSDWarden PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _WIN32_WINNT=0x0A00
    SSDW_SAFE_TEST_MODE=1
)
if(MSVC)
    target_compile_options(SSDWarden PRIVATE /W4 /permissive- /utf-8 /EHsc)
elseif(MINGW)
    target_compile_options(SSDWarden PRIVATE -Wall -Wextra -Wpedantic)
    target_link_options(SSDWarden PRIVATE -municode -static -static-libgcc -static-libstdc++)
endif()

add_custom_command(TARGET SSDWarden POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:SSDWarden>/data"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/data/endurance.db"
            "$<TARGET_FILE_DIR:SSDWarden>/data/endurance.db"
)

add_executable(ssdw_controller_probe tools/controller-probe/ControllerProbe.cpp)
target_link_libraries(ssdw_controller_probe PRIVATE ssdw_windows advapi32)
target_compile_features(ssdw_controller_probe PRIVATE cxx_std_20)
if(MSVC)
    target_compile_options(ssdw_controller_probe PRIVATE /W4 /permissive- /utf-8 /EHsc)
elseif(MINGW)
    target_compile_options(ssdw_controller_probe PRIVATE -Wall -Wextra -Wpedantic)
    target_link_options(ssdw_controller_probe PRIVATE -static -static-libgcc -static-libstdc++)
endif()
add_custom_command(TARGET ssdw_controller_probe POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_FILE_DIR:ssdw_controller_probe>/data"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/data/endurance.db"
            "$<TARGET_FILE_DIR:ssdw_controller_probe>/data/endurance.db"
)

if(SSDW_BUILD_TESTS)
    enable_testing()
    add_executable(ssdw_tests tests/CoreTests.cpp)
    target_link_libraries(ssdw_tests PRIVATE ssdw_core)
    target_compile_features(ssdw_tests PRIVATE cxx_std_20)
    target_compile_definitions(ssdw_tests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    if(MSVC)
        target_compile_options(ssdw_tests PRIVATE /W4 /permissive- /utf-8 /EHsc)
    elseif(MINGW)
        target_compile_options(ssdw_tests PRIVATE -Wall -Wextra -Wpedantic)
        target_link_options(ssdw_tests PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
    add_test(NAME ssdw_core_tests COMMAND ssdw_tests)
endif()
