"""Pinned SDK discovery and validation, shared by install/build/format tooling."""

from pathlib import Path
import os
import platform
import re
import subprocess
import sys

if __package__:
    from .qt_windows_patch import validate_receipt
else:
    from qt_windows_patch import validate_receipt

ROOT = Path(__file__).resolve().parent.parent
VERSION = "6.12.1"
COMPONENTS = (
    "Core",
    "Gui",
    "Widgets",
    "Qml",
    "Quick",
    "QuickShapes",
    "QuickEffects",
    "Multimedia",
    "QuickControls2",
    "QuickDialogs2",
    "ShaderTools",
    "Svg",
    "Sql",
    "Network",
    "WebSockets",
    "Concurrent",
    "Test",
)


def require_python():
    if sys.version_info < (3, 12):
        version = ".".join(str(part) for part in sys.version_info[:3])
        raise RuntimeError(
            f"Python 3.12+ is required (running {version}). "
            "Use python3.12 on macOS/Linux or py -3.12 on Windows."
        )


def official_kit():
    """Official native desktop kits; Linux ARM64 requires glibc 2.39 or newer."""
    if sys.platform == "darwin":
        return "mac", "clang_64", "macos"
    if sys.platform == "win32":
        arm = platform.machine().lower() in {"arm64", "aarch64"}
        return (
            ("windows_arm64", "win64_msvc2022_arm64", "msvc2022_arm64")
            if arm
            else ("windows", "win64_msvc2022_64", "msvc2022_64")
        )
    if sys.platform.startswith("linux"):
        machine = platform.machine().lower()
        if machine in {"x86_64", "amd64"}:
            return "linux", "linux_gcc_64", "gcc_64"
        if machine in {"arm64", "aarch64"}:
            return "linux_arm64", "linux_gcc_arm64", "gcc_arm64"
    raise RuntimeError("No official desktop Qt kit for this platform; use --source explicitly")


def official_prefix():
    return ROOT / "build/qt-official" / VERSION / official_kit()[2]


def source_prefix():
    return ROOT / "build/qt-sdk" / VERSION


def preferred_prefix():
    if official_prefix().is_dir():
        return official_prefix()
    return source_prefix()


def validate_sdk(prefix, *, require_windows_patches=True):
    """Reject partial installs and version drift before configuring the app."""
    require_python()
    prefix = Path(prefix).resolve()
    components = COMPONENTS + (("WaylandClient",) if sys.platform.startswith("linux") else ())
    missing = [
        name
        for name in components
        if not (prefix / f"lib/cmake/Qt6{name}/Qt6{name}Config.cmake").is_file()
    ]
    if missing:
        raise RuntimeError(f"Incomplete Qt SDK at {prefix}: {', '.join(missing)}")
    # The SQL package imports every installed driver target, even when the app
    # only uses SQLite. A pruned binary with an intact target breaks configure.
    for target in (prefix / "lib/cmake/Qt6Sql").glob("*Targets-*.cmake"):
        for relative in re.findall(
            r'\$\{_IMPORT_PREFIX\}/(plugins/sqldrivers/[^";]+)',
            target.read_text(encoding="utf-8"),
        ):
            if not (prefix / relative).is_file():
                raise RuntimeError(
                    f"Incomplete Qt SDK at {prefix}: {relative} is missing ({target.name})"
                )
    # Covers from the recommendation service include real WebP payloads.
    # Validate the optional codec for both cached and freshly installed kits.
    webp_name = (
        "qwebp.dll"
        if sys.platform == "win32"
        else "libqwebp.dylib" if sys.platform == "darwin" else "libqwebp.so"
    )
    if not (prefix / "plugins/imageformats" / webp_name).is_file():
        raise RuntimeError(
            f"Incomplete Qt SDK at {prefix}: plugins/imageformats/{webp_name} is missing"
        )
    qmake = prefix / "bin" / ("qmake.exe" if sys.platform == "win32" else "qmake")
    reported = subprocess.check_output([str(qmake), "-query", "QT_VERSION"], text=True).strip()
    if reported != VERSION:
        raise RuntimeError(f"Expected Qt {VERSION}, found {reported} at {prefix}")
    if sys.platform == "win32" and require_windows_patches:
        validate_receipt(prefix, check_compiler=bool(os.environ.get("VCToolsVersion")))
    return prefix


def cached_prefix(build):
    """Use the resolved Qt package, not an arbitrary CMAKE_PREFIX_PATH list."""
    cache = Path(build) / "CMakeCache.txt"
    if cache.is_file():
        for line in cache.read_text(encoding="utf-8").splitlines():
            if line.startswith("Qt6_DIR:"):
                return Path(line.split("=", 1)[1]).parent.parent.parent.resolve()
    return None
