cmake_minimum_required(VERSION 3.24)

# Link MSVC CRT statically (/MT) so SSDWarden runs in bare WinPE x64 without vcruntime/msvcp DLLs.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

project(SSDWarden VERSION 0.3.2 LANGUAGES CXX RC)

if(NOT WIN32)
    message(FATAL_ERROR "SSDWarden targets Windows 10/11 and WinPE x64 only.")
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "SSDWarden must be built as x64.")
endif()

option(SSDW_BUILD_TESTS "Build offline parser, policy and I/O tests" ON)
option(SSDW_ENABLE_ERASE "Compile hardware erase submission (requires explicit runtime confirmation)" ON)

# All targets use the same language/warning policy. Static runtime linkage is
# applied to both MSVC (via CMAKE_MSVC_RUNTIME_LIBRARY) and MinGW executables.
function(ssdw_configure_target target)
    target_compile_features(${target} PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4 /permissive- /utf-8 /EHsc>)
    else()
        target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra -Wpedantic>)
    endif()
    get_target_property(target_type ${target} TYPE)
    if(MINGW AND target_type STREQUAL "EXECUTABLE")
        target_link_options(${target} PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
endfunction()

function(ssdw_copy_database target)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${target}>/data"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/data/endurance.db"
                "$<TARGET_FILE_DIR:${target}>/data/endurance.db"
    )
endfunction()

add_library(ssdw_core STATIC
    src/common/Models.cpp
    src/common/Text.cpp
    src/common/StorageDescriptor.cpp
    src/endurance/EnduranceDatabase.cpp
    src/endurance/EnduranceMatcher.cpp
    src/ata/AtaIdentify.cpp
    src/ata/AtaSmart.cpp
    src/nvme/NvmeIdentify.cpp
    src/nvme/NvmeHealth.cpp
    src/nvme/NvmeSanitizeStatus.cpp
    src/erase/ErasePolicy.cpp
    src/erase/VolumeMapping.cpp
    src/benchmark/LinearRead.cpp
)
target_include_directories(ssdw_core PUBLIC src)
target_compile_features(ssdw_core PUBLIC cxx_std_20)
target_compile_definitions(ssdw_core PUBLIC
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00
)
ssdw_configure_target(ssdw_core)

add_library(ssdw_windows STATIC
    src/common/DeviceEnumerator.cpp
    src/common/WinStorageUtils.cpp
    src/ata/AtaDevice.cpp
    src/nvme/NvmeDevice.cpp
    src/logging/Logger.cpp
    src/erase/EraseSafety.cpp
    src/erase/EraseEngine.cpp
    src/benchmark/LinearReadDisk.cpp
)
target_link_libraries(ssdw_windows PUBLIC ssdw_core)
target_compile_definitions(ssdw_windows PUBLIC
    SSDW_ENABLE_ERASE=$<BOOL:${SSDW_ENABLE_ERASE}>
    SSDW_SAFE_TEST_MODE=$<NOT:$<BOOL:${SSDW_ENABLE_ERASE}>>
)
ssdw_configure_target(ssdw_windows)

set(SSDW_UI_SOURCES
    src/app/MainWindow.cpp
    src/app/UiTheme.cpp
    src/app/DiskDetails.cpp
    src/app/EraseDialog.cpp
    src/app/ReadBenchmarkDialog.cpp
)
add_executable(SSDWarden WIN32 src/app/Main.cpp ${SSDW_UI_SOURCES} resources/SSDWarden.rc)
set_source_files_properties(resources/SSDWarden.rc PROPERTIES
    OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/app.manifest")
target_link_libraries(SSDWarden PRIVATE ssdw_windows comctl32 shell32 advapi32 gdi32 user32)
target_compile_definitions(SSDWarden PRIVATE SSDW_VERSION="${PROJECT_VERSION}")
ssdw_configure_target(SSDWarden)
if(MSVC)
    target_link_options(SSDWarden PRIVATE /MANIFEST:NO)
elseif(MINGW)
    target_link_options(SSDWarden PRIVATE -municode)
endif()
ssdw_copy_database(SSDWarden)

add_executable(ssdw_controller_probe tools/controller-probe/ControllerProbe.cpp)
target_link_libraries(ssdw_controller_probe PRIVATE ssdw_windows advapi32)
ssdw_configure_target(ssdw_controller_probe)
ssdw_copy_database(ssdw_controller_probe)

if(SSDW_BUILD_TESTS)
    enable_testing()

    function(ssdw_add_test target test_name library)
        add_executable(${target} ${ARGN})
        target_link_libraries(${target} PRIVATE ${library})
        ssdw_configure_target(${target})
        add_test(NAME ${test_name} COMMAND ${target})
    endfunction()

    ssdw_add_test(ssdw_tests ssdw_core_tests ssdw_core tests/CoreTests.cpp)
    ssdw_add_test(ssdw_erase_policy_tests ssdw_erase_policy_tests ssdw_core tests/ErasePolicyTests.cpp)

    # The enabled workflow uses fake device entry points, not ssdw_windows.
    ssdw_add_test(ssdw_erase_workflow_tests ssdw_erase_workflow_tests ssdw_core
        tests/EraseWorkflowTests.cpp src/erase/EraseEngine.cpp src/logging/Logger.cpp)
    target_compile_definitions(ssdw_erase_workflow_tests PRIVATE SSDW_ENABLE_ERASE=1)

    ssdw_add_test(ssdw_safe_mode_tests ssdw_safe_mode_tests ssdw_core
        tests/SafeModeTests.cpp src/erase/EraseEngine.cpp src/logging/Logger.cpp)
    target_compile_definitions(ssdw_safe_mode_tests PRIVATE SSDW_ENABLE_ERASE=0)

    ssdw_add_test(ssdw_linear_read_tests ssdw_linear_read_tests ssdw_core tests/LinearReadTests.cpp)
    ssdw_add_test(ssdw_read_io_tests ssdw_read_io_tests ssdw_windows tests/ReadOnlyIoTests.cpp)
    ssdw_add_test(ssdw_storage_descriptor_tests ssdw_storage_descriptor_tests ssdw_core tests/StorageDescriptorTests.cpp)
    ssdw_add_test(ssdw_volume_mapping_tests ssdw_volume_mapping_tests ssdw_core tests/VolumeMappingTests.cpp)

    # Interactive visual QA only. Fake backends, no ssdw_windows or device I/O.
    add_executable(ssdw_ui_preview WIN32 tests/UiPreview.cpp ${SSDW_UI_SOURCES}
        src/logging/Logger.cpp resources/ui-preview.rc)
    set_source_files_properties(resources/ui-preview.rc PROPERTIES
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/ui-preview.manifest")
    target_link_libraries(ssdw_ui_preview PRIVATE ssdw_core comctl32 shell32 advapi32 gdi32 user32)
    target_compile_definitions(ssdw_ui_preview PRIVATE SSDW_ENABLE_ERASE=1 SSDW_VERSION="${PROJECT_VERSION}")
    ssdw_configure_target(ssdw_ui_preview)
    if(MSVC)
        target_link_options(ssdw_ui_preview PRIVATE /MANIFEST:NO)
    elseif(MINGW)
        target_link_options(ssdw_ui_preview PRIVATE -municode)
    endif()
endif()
