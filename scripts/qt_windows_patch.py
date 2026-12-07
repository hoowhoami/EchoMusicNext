"""Build and attest the pinned Windows QtGui/QPA backports, without rebuilding QtQml."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
PATCH_DIRECTORY = ROOT / "tools/qt/windows-vsync"
RECEIPT = ".echo-qtbase-vsync.json"
BUILD_RECEIPT = "echo-qtbase-vsync.json"


def digest(file):
    with Path(file).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def manifest():
    file = PATCH_DIRECTORY / "manifest.json"
    data = json.loads(file.read_text(encoding="utf-8"))
    if data["schema"] != 1 or data["version"] != "6.12.1":
        raise RuntimeError("Audit the Windows Qt patches before changing the SDK")
    for patch in data["patches"]:
        if digest(PATCH_DIRECTORY / patch["file"]) != patch["sha256"]:
            raise RuntimeError(f"Qt patch checksum differs: {patch['file']}")
    identity = hashlib.sha256(file.read_bytes())
    for recipe in data["recipeFiles"]:
        identity.update((ROOT / recipe).read_bytes())
    return data, identity.hexdigest()


def native_arch():
    machine = platform.machine().lower()
    if machine in {"amd64", "x86_64", "x64"}:
        return "x64"
    if machine in {"arm64", "aarch64"}:
        return "arm64"
    raise RuntimeError(f"Unsupported Windows Qt architecture: {machine}")


def pe_arch(file):
    with Path(file).open("rb") as stream:
        if stream.read(2) != b"MZ":
            raise RuntimeError(f"Not a Windows PE binary: {file}")
        stream.seek(0x3C)
        offset = stream.read(4)
        if len(offset) != 4:
            raise RuntimeError(f"Truncated PE header: {file}")
        stream.seek(struct.unpack("<I", offset)[0])
        header = stream.read(6)
    if len(header) != 6 or header[:4] != b"PE\0\0":
        raise RuntimeError(f"Invalid PE header: {file}")
    arch = {0x8664: "x64", 0xAA64: "arm64"}.get(struct.unpack("<H", header[4:])[0])
    if not arch:
        raise RuntimeError(f"Unsupported PE architecture: {file}")
    return arch


def compiler_environment(arch):
    target = os.environ.get("VSCMD_ARG_TGT_ARCH", "").lower()
    version = os.environ.get("VCToolsVersion", "")
    sdk = os.environ.get("WindowsSDKVersion", "").rstrip("\\/")
    if target != arch or not version or not sdk or not shutil.which("cl"):
        raise RuntimeError(f"Prepare Qt in an MSVC 2022 {arch} developer environment")
    return {"msvc": version, "windowsSdk": sdk, "arch": arch}


def artifact_names(data, configurations):
    return data["artifacts"] + (data["debugArtifacts"] if "Debug" in configurations else [])


def validate_receipt(prefix, arch=None, *, check_compiler=False, configuration="Release"):
    prefix = Path(prefix)
    data, identity = manifest()
    try:
        receipt = json.loads((prefix / RECEIPT).read_text(encoding="utf-8"))
        if (
            receipt["schema"] != 1
            or receipt["version"] != data["version"]
            or receipt["patchset"] != identity
            or receipt["source"] != data["source"]
            or receipt["patches"] != data["patches"]
            or receipt["arch"] != (arch or native_arch())
            or configuration not in receipt["configurations"]
            or receipt["configurations"] not in (["Release"], ["Release", "Debug"])
            or set(receipt["artifacts"]) != set(artifact_names(data, receipt["configurations"]))
        ):
            raise ValueError("stale patch identity or architecture")
        for name, expected in receipt["artifacts"].items():
            if digest(prefix / name) != expected:
                raise ValueError(f"modified artifact: {name}")
        for patch in data["patches"]:
            if digest(prefix / "share/echomusicnext-qt-patches" / patch["file"]) != patch["sha256"]:
                raise ValueError(f"missing or modified backport source: {patch['file']}")
        for recipe in data["recipeFiles"]:
            if digest(prefix / "share/echomusicnext-qt-patches/recipe" / recipe) != digest(
                ROOT / recipe
            ):
                raise ValueError(f"modified build recipe: {recipe}")
        dlls = [name for name in receipt["artifacts"] if name.endswith(".dll")]
        for name in dlls:
            if pe_arch(prefix / name) != receipt["arch"]:
                raise ValueError(f"wrong PE architecture: {name}")
        header = "include/QtGui/6.12.1/QtGui/private/qdxgivsyncservice_p.h"
        if (
            receipt["artifacts"][header]
            != data["sourceFiles"]["src/gui/rhi/qdxgivsyncservice_p.h"]["after"]
        ):
            raise ValueError("QtGui private header does not match the backport")
        if check_compiler and receipt["toolchain"] != compiler_environment(receipt["arch"]):
            raise ValueError("MSVC or Windows SDK changed")
    except (OSError, KeyError, ValueError, TypeError) as error:
        raise RuntimeError(
            f"Windows Qt SDK has no valid DXGI backports at {prefix}: {error}. "
            f"Run python scripts/install-qt.py{' --debug' if configuration == 'Debug' else ''} "
            "in the target MSVC developer environment."
        ) from error
    return receipt


def run(args, *, cwd=None):
    print("+ " + " ".join(map(str, args)), flush=True)
    subprocess.run(list(map(str, args)), cwd=cwd, check=True)


def apply_patches(source):
    source = Path(source)
    data, _ = manifest()
    git = ["git", "-c", "core.autocrlf=false", "-c", "core.eol=lf"]
    revision = subprocess.check_output([*git, "rev-parse", "HEAD"], cwd=source, text=True).strip()
    if revision != data["source"]["commit"]:
        raise RuntimeError("QtBase source revision differs from the pinned SDK")
    changed = subprocess.check_output(
        [*git, "status", "--porcelain", "--untracked-files=all"], cwd=source, text=True
    )
    allowed = set(data["sourceFiles"])
    if any(line[3:] not in allowed for line in changed.splitlines()):
        raise RuntimeError("QtBase source contains changes outside the official patches")

    def matches(state):
        for name, hashes in data["sourceFiles"].items():
            file = source / name
            actual = digest(file) if file.is_file() else None
            if actual != hashes[state]:
                return False
        return True

    if matches("after"):
        return
    if not matches("before"):
        raise RuntimeError(
            "QtBase source is modified or partially patched; preserve it and use a clean source tree"
        )
    for patch in data["patches"]:
        file = PATCH_DIRECTORY / patch["file"]
        run([*git, "apply", "--check", file], cwd=source)
        run([*git, "apply", file], cwd=source)
    if not matches("after"):
        raise RuntimeError("QtBase patched source checksums differ")


def header_features(file):
    return dict(
        re.findall(
            r"^#define QT_FEATURE_(\w+)\s+(-?1)\s*$",
            Path(file).read_text(encoding="utf-8"),
            re.M,
        )
    )


def feature_headers(prefix):
    """Mirror the SDK's generated Core/Gui features, including private ABI switches."""
    prefix = Path(prefix)
    paths = []
    for module in ("QtCore", "QtGui"):
        paths.extend(sorted((prefix / "include" / module).rglob("*-config*.h")))
    if not paths:
        raise RuntimeError(f"Qt Core/Gui feature headers are missing at {prefix}")
    result = {}
    for file in paths:
        features = header_features(file)
        if features:
            result[file.relative_to(prefix).as_posix()] = features
    if not all(
        any(name.startswith("include/" + module + "/") for name in result)
        for module in ("QtCore", "QtGui")
    ):
        raise RuntimeError("Cannot identify both QtCore and QtGui SDK features")
    return result


def rebuilt_features(binary, expected):
    # QtFeature.cmake generates these in each module's binary directory during
    # configure. Public include forwarders are syncqt build outputs, so they
    # cannot be used to validate a newly configured tree yet.
    result = {}
    for name in expected:
        module = "corelib" if name.startswith("include/QtCore/") else "gui"
        result[name] = header_features(Path(binary) / "src" / module / Path(name).name)
    return result


def prepare_vulkan_headers(workspace):
    """Supply Qt's header-only Vulkan dependency without installing a Vulkan SDK."""
    data, _ = manifest()
    dependency = data["vulkanHeaders"]
    source = Path(workspace) / "vulkan-headers"
    git = ["git", "-c", "core.autocrlf=false", "-c", "core.eol=lf"]
    if not source.exists():
        run(
            [
                *git,
                "clone",
                "--depth",
                "1",
                "--branch",
                dependency["tag"],
                dependency["repository"],
                source,
            ]
        )
    revision = subprocess.check_output([*git, "rev-parse", "HEAD"], cwd=source, text=True).strip()
    changed = subprocess.check_output(
        [*git, "status", "--porcelain", "--untracked-files=all"], cwd=source, text=True
    )
    if revision != dependency["commit"] or changed.strip():
        raise RuntimeError("Vulkan-Headers source differs from the pinned build dependency")
    include = source / "include"
    if not (include / "vulkan/vulkan.h").is_file():
        raise RuntimeError("Pinned Vulkan-Headers include directory is incomplete")
    return include


def configure_arguments(source, binary, features, configuration="Release", *, vulkan_include=None):
    settings = {}
    for values in features.values():
        for name, value in values.items():
            if name in settings and settings[name] != value:
                raise RuntimeError(f"Conflicting SDK feature: {name}")
            settings[name] = value
    args = [
        "cmake",
        "-S",
        source,
        "-B",
        binary,
        "-G",
        "Ninja",
        f"-DCMAKE_BUILD_TYPE={configuration}",
        f"-DCMAKE_INSTALL_PREFIX={binary / 'unused-install'}",
        "-DQT_BUILD_TESTS=OFF",
        "-DQT_BUILD_EXAMPLES=OFF",
        "-DQT_BUILD_BENCHMARKS=OFF",
        "-DQT_BUILD_TOOLS_BY_DEFAULT=OFF",
        "-DFEATURE_force_debug_info=OFF",
        "-DFEATURE_separate_debug_info=OFF",
    ]
    args.extend(
        f"-DFEATURE_{name}={'ON' if value == '1' else 'OFF'}"
        for name, value in sorted(settings.items())
        if name not in {"force_debug_info", "separate_debug_info"}
    )
    if vulkan_include is not None:
        # FindWrapVulkanHeaders only needs includes. Keep the official SDK's
        # Vulkan ABI enabled without requiring a loader library or SDK tools.
        args.append(f"-DVulkan_INCLUDE_DIR={Path(vulkan_include).as_posix()}")
    if shutil.which("sccache"):
        args.extend(
            ["-DCMAKE_C_COMPILER_LAUNCHER=sccache", "-DCMAKE_CXX_COMPILER_LAUNCHER=sccache"]
        )
    return args


def write_receipt(prefix, toolchain, features, mode, configurations=None):
    prefix = Path(prefix)
    data, identity = manifest()
    for patch in data["patches"]:
        target = prefix / "share/echomusicnext-qt-patches" / patch["file"]
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(PATCH_DIRECTORY / patch["file"], target)
    for recipe in data["recipeFiles"]:
        target = prefix / "share/echomusicnext-qt-patches/recipe" / recipe
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / recipe, target)
    configurations = configurations or ["Release"]
    receipt = {
        "schema": 1,
        "version": data["version"],
        "arch": toolchain["arch"],
        "patchset": identity,
        "source": data["source"],
        "patches": data["patches"],
        "mode": mode,
        "toolchain": toolchain,
        "features": features,
        "configurations": configurations,
        "artifacts": {name: digest(prefix / name) for name in artifact_names(data, configurations)},
    }
    temporary = prefix / (RECEIPT + ".tmp")
    temporary.write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")
    os.replace(temporary, prefix / RECEIPT)
    validate_receipt(prefix, toolchain["arch"])
    return receipt


def prepare(prefix, *, debug=False):
    if sys.platform != "win32":
        raise RuntimeError("Qt DXGI component builds are Windows-only")
    prefix = Path(prefix).resolve()
    arch = native_arch()
    try:
        validate_receipt(
            prefix,
            arch,
            check_compiler=bool(os.environ.get("VCToolsVersion")),
            configuration="Debug" if debug else "Release",
        )
        return
    except RuntimeError:
        pass
    toolchain = compiler_environment(arch)
    data, identity = manifest()
    for name in ("Qt6Core.dll", "Qt6Cored.dll") if debug else ("Qt6Core.dll",):
        if pe_arch(prefix / "bin" / name) != arch:
            raise RuntimeError(f"Official QtCore SDK architecture differs: {name}")
    # The official SDK's source inventory must describe the exact base we rebuild.
    sbom = json.loads((prefix / "sbom/qtbase-6.12.1.spdx.json").read_text(encoding="utf-8"))
    owner = next((item for item in sbom["packages"] if item.get("name") == "qtbase"), {})
    if not owner.get("downloadLocation", "").endswith("@" + data["source"]["commit"]):
        raise RuntimeError("Official QtBase SDK source revision does not match the backport base")
    features = feature_headers(prefix)
    workspace = ROOT / "build/qt-vsync" / data["version"] / arch / identity[:16]
    source = workspace / "source"
    workspace.mkdir(parents=True, exist_ok=True)
    if not source.exists():
        run(
            [
                "git",
                "-c",
                "core.autocrlf=false",
                "clone",
                "--depth",
                "1",
                "--branch",
                "v" + data["version"],
                data["source"]["repository"],
                source,
            ]
        )
    run(
        [
            "git",
            "-c",
            "core.autocrlf=false",
            "submodule",
            "update",
            "--init",
            "--recursive",
            "--depth",
            "1",
        ],
        cwd=source,
    )
    apply_patches(source)
    jobs = int(os.environ.get("QT_BUILD_JOBS", str(min(os.cpu_count() or 2, 6))))
    if jobs < 1:
        raise RuntimeError("QT_BUILD_JOBS must be positive")
    configurations = ["Release", "Debug"] if debug else ["Release"]
    vulkan_include = (
        prepare_vulkan_headers(workspace)
        if any(values.get("vulkan") == "1" for values in features.values())
        else None
    )
    replacements = {}
    for configuration in configurations:
        binary = workspace / configuration
        run(
            configure_arguments(
                source, binary, features, configuration, vulkan_include=vulkan_include
            )
        )
        if rebuilt_features(binary, features) != features:
            raise RuntimeError(
                "Rebuilt QtCore/QtGui feature configuration differs from the official SDK"
            )
        run(
            [
                "cmake",
                "--build",
                binary,
                "--target",
                "Gui",
                "QWindowsIntegrationPlugin",
                "--parallel",
                jobs,
            ]
        )
        names = data["artifacts"] if configuration == "Release" else data["debugArtifacts"]
        replacements.update({name: binary / name for name in names})
    header = "include/QtGui/6.12.1/QtGui/private/qdxgivsyncservice_p.h"
    replacements[header] = source / "src/gui/rhi/qdxgivsyncservice_p.h"
    for name in (name for name in replacements if name.endswith(".dll")):
        if pe_arch(replacements[name]) != arch:
            raise RuntimeError(f"Qt patch build produced the wrong architecture: {name}")
    # Stage every file before replacing any SDK artifact; publish the receipt last.
    # Windows refuses replacements while an app maps a DLL: report that failure,
    # never terminate the app or claim the incomplete transaction is valid.
    (prefix / RECEIPT).unlink(missing_ok=True)
    for name, file in replacements.items():
        target = prefix / (name + ".echo-new")
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(file, target)
    for name in replacements:
        os.replace(prefix / (name + ".echo-new"), prefix / name)
    write_receipt(prefix, toolchain, features, "official-components", configurations)
    # Keep configuration and logs, not a second permanent Qt compilation tree.
    for configuration in configurations:
        binary = workspace / configuration
        shutil.copyfile(binary / "CMakeCache.txt", workspace / (configuration + "-CMakeCache.txt"))
        shutil.rmtree(binary)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    if sys.version_info < (3, 12):
        parser.error("Use Python 3.12 or newer")
    parser.add_argument("--prefix", type=Path)
    parser.add_argument("--arch", choices=("x64", "arm64"))
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--build-receipt", type=Path)
    parser.add_argument("--cache-key", action="store_true")
    parser.add_argument("--configuration", choices=("Release", "Debug"), default="Release")
    args = parser.parse_args()
    if args.cache_key:
        _, identity = manifest()
        toolchain = compiler_environment(native_arch()) if sys.platform == "win32" else {}
        print(
            hashlib.sha256(json.dumps([identity, toolchain], sort_keys=True).encode()).hexdigest()
        )
        return
    if not args.prefix:
        parser.error("--prefix is required")
    if args.check:
        validate_receipt(
            args.prefix,
            args.arch,
            check_compiler=bool(os.environ.get("VCToolsVersion")),
            configuration=args.configuration,
        )
        if args.build_receipt:
            args.build_receipt.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(args.prefix / RECEIPT, args.build_receipt)
    else:
        prepare(args.prefix, debug=args.configuration == "Debug")


if __name__ == "__main__":
    try:
        main()
    except (RuntimeError, OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f"Qt DXGI backport preparation failed: {error}", file=sys.stderr)
        sys.exit(1)
