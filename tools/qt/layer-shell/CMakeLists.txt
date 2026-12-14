cmake_minimum_required(VERSION 3.29)
project(EchoLayerShellDependencies LANGUAGES CXX)

# LayerShellQt uses private QtWayland headers. Build both native targets with
# the exact same Qt kit as the player, outside the reusable SDK.
include(ExternalProject)
find_package(Qt6 6.12.1 EXACT REQUIRED COMPONENTS Core)
set(prefix "${CMAKE_BINARY_DIR}/prefix")
ExternalProject_Add(
    ecm
    URL https://download.kde.org/stable/frameworks/6.30/extra-cmake-modules-6.30.0.tar.xz
        https://download.kde.org/Attic/frameworks/6.30/extra-cmake-modules-6.30.0.tar.xz
    URL_HASH SHA256=22c9f7ff930dae7329faebf2942d2424f4a298c43bb3f11e217be6b12f227f6e
    TLS_VERIFY ON
    CMAKE_ARGS -DCMAKE_INSTALL_PREFIX=${prefix} -DBUILD_DOC=OFF -DBUILD_TESTING=OFF
)
ExternalProject_Add(
    layershell
    DEPENDS ecm
    DOWNLOAD_DIR ${CMAKE_BINARY_DIR}/downloads
    URL https://download.kde.org/stable/plasma/6.8.4/layer-shell-qt-6.8.4.tar.xz
        https://download.kde.org/Attic/plasma/6.8.4/layer-shell-qt-6.8.4.tar.xz
    URL_HASH SHA256=56a82dfa65ac139561bc27c68768746ba4ad521eb85112b3c41308bf301c9130
    TLS_VERIFY ON
    CMAKE_ARGS -DCMAKE_BUILD_TYPE=Release
               -DCMAKE_SKIP_INSTALL_RPATH=ON
               "-DCMAKE_CXX_FLAGS=-include \"${CMAKE_CURRENT_SOURCE_DIR}/wayland-compat.h\""
               -DCMAKE_PREFIX_PATH=${CMAKE_PREFIX_PATH}
               -DQt6_DIR=${Qt6_DIR}
               -DECM_DIR=${prefix}/share/ECM/cmake
               -DCMAKE_INSTALL_PREFIX=${prefix}
               -DKDE_INSTALL_LIBDIR=lib
               -DKDE_INSTALL_USE_QT_SYS_PATHS=OFF
               -DKDE_INSTALL_QTPLUGINDIR=plugins
               -DBUILD_SHARED_LIBS=ON
    BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --parallel 3
    INSTALL_COMMAND ${CMAKE_COMMAND} --install <BINARY_DIR>
    COMMAND ${CMAKE_COMMAND} -E copy_directory <SOURCE_DIR>/LICENSES ${prefix}/licenses
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_BINARY_DIR}/downloads/layer-shell-qt-6.8.4.tar.xz
            ${prefix}/licenses/layer-shell-qt-6.8.4.tar.xz
)
