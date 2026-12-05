# Windows Qt 6.12.1 must contain the pinned upstream DXGI backports.
# Check the resolved package rather than an arbitrary CMAKE_PREFIX_PATH entry.
if(WIN32)
    find_package(Python3 3.12 REQUIRED COMPONENTS Interpreter)
    get_filename_component(echo_qt_patch_prefix "${Qt6_DIR}/../../.." REALPATH)
    if(MSVC_CXX_ARCHITECTURE_ID STREQUAL "ARM64"
       OR CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "ARM64"
       OR CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$"
    )
        set(echo_qt_patch_arch arm64)
    else()
        set(echo_qt_patch_arch x64)
    endif()
    set(echo_qt_patch_configuration Release)
    if(CMAKE_BUILD_TYPE STREQUAL "Debug" OR "Debug" IN_LIST CMAKE_CONFIGURATION_TYPES)
        set(echo_qt_patch_configuration Debug)
    endif()
    execute_process(
        COMMAND
            "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/scripts/qt_windows_patch.py" --check
            --prefix "${echo_qt_patch_prefix}" --arch "${echo_qt_patch_arch}" --configuration
            "${echo_qt_patch_configuration}" --build-receipt
            "${CMAKE_BINARY_DIR}/echo-qtbase-vsync.json"
        RESULT_VARIABLE echo_qt_patch_status
        OUTPUT_VARIABLE echo_qt_patch_output
        ERROR_VARIABLE echo_qt_patch_error
    )
    if(NOT echo_qt_patch_status EQUAL 0)
        message(
            FATAL_ERROR
                "Windows Qt backport validation failed:\n${echo_qt_patch_output}${echo_qt_patch_error}"
        )
    endif()
    file(GLOB echo_qt_patch_inputs CONFIGURE_DEPENDS
         "${PROJECT_SOURCE_DIR}/tools/qt/windows-vsync/*.patch"
    )
    set_property(
        DIRECTORY
        APPEND
        PROPERTY CMAKE_CONFIGURE_DEPENDS
                 "${echo_qt_patch_prefix}/.echo-qtbase-vsync.json"
                 "${PROJECT_SOURCE_DIR}/tools/qt/windows-vsync/manifest.json"
                 "${PROJECT_SOURCE_DIR}/scripts/qt_windows_patch.py"
                 "${PROJECT_SOURCE_DIR}/scripts/build-qt.py"
                 ${echo_qt_patch_inputs}
    )
endif()
