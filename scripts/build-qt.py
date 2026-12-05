"""Explicitly build pinned Qt sources and Windows backports on the target host.

Includes Multimedia for optional album video; verification uses the system browser.
The source superproject pins its module commits. This
script is only selected by install-qt.py --source; default SDK/CI installation
uses official prebuilt packages. A matching preinstalled SDK also works.
"""

import pathlib
import subprocess
import os
import sys
from qt_sdk import VERSION, source_prefix
from qt_windows_patch import (
    apply_patches,
    compiler_environment,
    feature_headers,
    native_arch,
    write_receipt,
)

root = pathlib.Path(__file__).resolve().parent.parent
source = root / "build/qt-sources" / VERSION
binary = root / "build/qt-build" / VERSION
prefix = source_prefix()
modules = [
    "qtbase",
    "qtmultimedia",
    "qtwebsockets",
    "qtshadertools",
    "qtsvg",
    "qtimageformats",
    "qtdeclarative",
    "qttools",  # Linguist extraction/compilation is part of the development SDK.
]
if sys.platform.startswith("linux"):
    modules.append("qtwayland")  # Wayland QPA lives outside qtbase's X11 plugin.
expected_commit = "88bc9efbe213208113439d7cb3e119469784f363"  # Peeled official v6.12.1 tag


def run(*args, cwd=None):
    subprocess.run(args, cwd=cwd, check=True)


if not source.exists():
    run(
        "git",
        "-c",
        "core.autocrlf=false",
        "-c",
        "core.eol=lf",
        "clone",
        "--branch",
        "v" + VERSION,
        "--depth",
        "1",
        "https://code.qt.io/qt/qt5.git",
        str(source),
    )
if (
    subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=source, text=True).strip()
    != expected_commit
):
    raise RuntimeError("Qt source commit differs from the audited 6.12.1 tag")
# Keep source bytes consistent across Windows and Unix.
run(
    "git",
    "-c",
    "core.autocrlf=false",
    "-c",
    "core.eol=lf",
    "submodule",
    "update",
    "--init",
    "--recursive",
    "--depth",
    "1",
    *modules,
    cwd=source,
)
if sys.platform == "win32":
    apply_patches(source / "qtbase")
jobs = int(os.environ.get("QT_BUILD_JOBS", str(min(os.cpu_count() or 2, 6))))
if jobs < 1:
    raise RuntimeError("QT_BUILD_JOBS must be a positive integer")
platform_flags = ["-DCMAKE_OSX_DEPLOYMENT_TARGET=14.4"] if sys.platform == "darwin" else []
if sys.platform.startswith("linux"):
    # Ubuntu 22.04 ships the supported FFmpeg 4.4 floor. Fail configuration
    # instead of silently building a video module without a decoding backend.
    platform_flags.append("-DFEATURE_ffmpeg=ON")
run(
    "cmake",
    "-S",
    str(source),
    "-B",
    str(binary),
    "-G",
    "Ninja",
    "-DCMAKE_BUILD_TYPE=Release",
    "-DCMAKE_INSTALL_PREFIX=" + str(prefix),
    "-DQT_BUILD_EXAMPLES=OFF",
    "-DQT_BUILD_TESTS=OFF",
    "-DQT_BUILD_SUBMODULES=" + ";".join(modules),
    "-DPython3_EXECUTABLE=" + sys.executable,
    *platform_flags,
)
run(
    "cmake",
    "--build",
    str(binary),
    "--parallel",
    str(jobs),
)
run("cmake", "--install", str(binary))
if sys.platform == "win32":
    write_receipt(
        prefix, compiler_environment(native_arch()), feature_headers(prefix), "source-sdk"
    )

print("Qt SDK:", prefix)
