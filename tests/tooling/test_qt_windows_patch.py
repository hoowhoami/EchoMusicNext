"""Exercise the Windows SDK backport transaction and fail-closed provenance checks."""

import copy
import difflib
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import qt_windows_patch as qt
import qt_sdk


def pe(arch):
    data = bytearray(160)
    data[:2] = b"MZ"
    struct.pack_into("<I", data, 0x3C, 128)
    data[128:132] = b"PE\0\0"
    struct.pack_into("<H", data, 132, {"x64": 0x8664, "arm64": 0xAA64}[arch])
    return data


class WindowsQtPatchTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="echo-qt-backport-")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.prefix = self.root / "sdk"
        self.prefix.mkdir()
        self.manifest, _ = qt.manifest()
        self.toolchain = {"msvc": "14.44", "windowsSdk": "10.0.26100.0", "arch": "x64"}
        for name in self.manifest["artifacts"] + self.manifest["debugArtifacts"]:
            file = self.prefix / name
            file.parent.mkdir(parents=True, exist_ok=True)
            if name.endswith(".dll"):
                file.write_bytes(pe("x64"))
            elif name.endswith(".h"):
                # Unit fixtures do not depend on private local evidence. The
                # expected hash is injected only for this header's test bytes.
                file.write_text("// patched Qt private header\n")
            else:
                file.write_bytes(b"import library")
        self.data = copy.deepcopy(self.manifest)
        self.data["sourceFiles"]["src/gui/rhi/qdxgivsyncservice_p.h"]["after"] = qt.digest(
            self.prefix / "include/QtGui/6.12.1/QtGui/private/qdxgivsyncservice_p.h"
        )
        _, self.identity = qt.manifest()
        self.manifest_mock = patch.object(qt, "manifest", return_value=(self.data, self.identity))
        self.manifest_mock.start()
        self.addCleanup(self.manifest_mock.stop)
        qt.write_receipt(self.prefix, self.toolchain, {}, "official-components")

    def test_official_patch_bytes_match_manifest(self):
        self.manifest_mock.stop()
        data, identity = qt.manifest()
        self.assertEqual(len(data["patches"]), 2)
        self.assertEqual(len(identity), 64)
        self.assertEqual(data["source"]["commit"], "5af1a37e31a869cd6eb8a73d82e2c71a450e6634")

    def test_receipt_accepts_exact_files_and_rejects_each_changed_artifact(self):
        self.assertEqual(qt.validate_receipt(self.prefix, "x64")["arch"], "x64")
        for name in self.data["artifacts"]:
            with self.subTest(name=name):
                file = self.prefix / name
                original = file.read_bytes()
                file.write_bytes(original + b"modified")
                with self.assertRaisesRegex(RuntimeError, "modified artifact"):
                    qt.validate_receipt(self.prefix, "x64")
                file.write_bytes(original)

    def test_stale_missing_wrong_arch_and_incomplete_receipts_are_rejected(self):
        file = self.prefix / qt.RECEIPT
        original = file.read_bytes()
        file.unlink()
        with self.assertRaisesRegex(RuntimeError, "no valid DXGI backports"):
            qt.validate_receipt(self.prefix, "x64")
        for field, value in [("patchset", "old"), ("arch", "arm64"), ("artifacts", {})]:
            data = json.loads(original)
            data[field] = value
            file.write_text(json.dumps(data))
            with self.assertRaises(RuntimeError):
                qt.validate_receipt(self.prefix, "x64")
        file.write_bytes(original)

    def test_mismatched_pe_and_missing_patch_sources_fail(self):
        file = self.prefix / "bin/Qt6Gui.dll"
        file.write_bytes(pe("arm64"))
        receipt = json.loads((self.prefix / qt.RECEIPT).read_text())
        receipt["artifacts"]["bin/Qt6Gui.dll"] = qt.digest(file)
        (self.prefix / qt.RECEIPT).write_text(json.dumps(receipt))
        with self.assertRaisesRegex(RuntimeError, "wrong PE"):
            qt.validate_receipt(self.prefix, "x64")
        file.write_bytes(pe("x64"))
        qt.write_receipt(self.prefix, self.toolchain, {}, "official-components")
        cached_patch = (
            self.prefix / "share/echomusicnext-qt-patches" / self.data["patches"][0]["file"]
        )
        cached_patch.unlink()
        with self.assertRaises(RuntimeError):
            qt.validate_receipt(self.prefix, "x64")

    def test_debug_requires_explicit_component_build(self):
        with self.assertRaises(RuntimeError):
            qt.validate_receipt(self.prefix, "x64", configuration="Debug")
        qt.write_receipt(
            self.prefix, self.toolchain, {}, "official-components", ["Release", "Debug"]
        )
        qt.validate_receipt(self.prefix, "x64", configuration="Debug")
        (self.prefix / "plugins/platforms/qwindowsd.dll").write_bytes(b"corrupt")
        with self.assertRaises(RuntimeError):
            qt.validate_receipt(self.prefix, "x64", configuration="Debug")

    def test_toolchain_change_is_detected_before_reusing_cache(self):
        with patch.object(
            qt, "compiler_environment", return_value={**self.toolchain, "msvc": "14.45"}
        ):
            with self.assertRaisesRegex(RuntimeError, "MSVC or Windows SDK changed"):
                qt.validate_receipt(self.prefix, "x64", check_compiler=True)

    def test_cmake_gate_captures_sdk_and_rejects_stale_binary(self):
        import shutil

        repository = self.root / "repository"
        scripts = repository / "scripts"
        scripts.mkdir(parents=True)
        shutil.copyfile(ROOT / "scripts/qt_windows_patch.py", scripts / "qt_windows_patch.py")
        shutil.copyfile(ROOT / "scripts/build-qt.py", scripts / "build-qt.py")
        vendor = repository / "tools/qt/windows-vsync"
        shutil.copytree(ROOT / "tools/qt/windows-vsync", vendor)
        (vendor / "manifest.json").write_text(json.dumps(self.data))
        with patch.object(qt, "PATCH_DIRECTORY", vendor):
            self.manifest_mock.stop()
            qt.write_receipt(self.prefix, self.toolchain, {}, "official-components")
        project = repository / "CMakeLists.txt"
        project.write_text(
            "cmake_minimum_required(VERSION 3.28)\nproject(QtPatchGate NONE)\n"
            "set(WIN32 TRUE)\nset(CMAKE_SYSTEM_PROCESSOR AMD64)\n"
            f'set(Qt6_DIR "{self.prefix.as_posix()}/lib/cmake/Qt6")\n'
            f'include("{(ROOT / "cmake/QtWindowsPatch.cmake").as_posix()}")\n'
        )
        output = self.root / "cmake-output"
        command = [
            "cmake",
            "-S",
            str(repository),
            "-B",
            str(output),
            f"-DPython3_EXECUTABLE={sys.executable}",
        ]
        subprocess.run(command, check=True, capture_output=True)
        self.assertEqual(
            (output / qt.BUILD_RECEIPT).read_bytes(), (self.prefix / qt.RECEIPT).read_bytes()
        )
        for name in ("bin/Qt6Gui.dll", "plugins/platforms/qwindows.dll"):
            (self.prefix / name).write_bytes(pe("arm64"))
        with patch.object(qt, "PATCH_DIRECTORY", vendor):
            qt.write_receipt(
                self.prefix, {**self.toolchain, "arch": "arm64"}, {}, "official-components"
            )
        project.write_text(project.read_text().replace("AMD64", "ARM64"))
        subprocess.run(command, check=True, capture_output=True)
        self.assertEqual(json.loads((output / qt.BUILD_RECEIPT).read_text())["arch"], "arm64")
        (self.prefix / "plugins/platforms/qwindows.dll").write_bytes(b"stale")
        result = subprocess.run(command, capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Windows Qt backport validation failed", result.stderr)

    def test_prepared_sdk_does_not_compile_again(self):
        with (
            patch.object(qt.sys, "platform", "win32"),
            patch.object(qt, "native_arch", return_value="x64"),
            patch.object(qt, "compiler_environment", return_value=self.toolchain),
            patch.object(qt, "run") as commands,
        ):
            qt.prepare(self.prefix)
            commands.assert_not_called()

    def test_component_build_replaces_only_gui_qpa_and_matching_development_files(self):
        for module, stem in [("QtCore", "qtcore"), ("QtGui", "qtgui")]:
            file = self.prefix / f"include/{module}/{stem}-config.h"
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_text(
                "#define QT_FEATURE_shared 1\n"
                + ("#define QT_FEATURE_vulkan 1\n" if module == "QtGui" else "")
            )
        features = qt.feature_headers(self.prefix)
        sbom = self.prefix / "sbom/qtbase-6.12.1.spdx.json"
        sbom.parent.mkdir()
        sbom.write_text(
            json.dumps(
                {
                    "packages": [
                        {
                            "name": "qtbase",
                            "downloadLocation": "git://qtbase@" + self.data["source"]["commit"],
                        }
                    ]
                }
            )
        )
        core = self.prefix / "bin/Qt6Core.dll"
        core.write_bytes(pe("x64") + b"preserve official Core")
        (self.prefix / "bin/Qt6Cored.dll").write_bytes(pe("x64"))
        for recipe in self.data["recipeFiles"]:
            target = self.root / recipe
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes((ROOT / recipe).read_bytes())
        (self.prefix / qt.RECEIPT).unlink()
        original_header = (
            self.prefix / "include/QtGui/6.12.1/QtGui/private/qdxgivsyncservice_p.h"
        ).read_bytes()
        commands = []

        def execute(args, cwd=None):
            args = list(map(str, args))
            commands.append(args)
            if "clone" in args:
                source = Path(args[-1])
                (source / "src/gui/rhi").mkdir(parents=True)
                (source / "src/gui/rhi/qdxgivsyncservice_p.h").write_bytes(original_header)
            if args[:2] == ["cmake", "-S"]:
                binary = Path(args[args.index("-B") + 1])
                binary.mkdir(parents=True, exist_ok=True)
                (binary / "CMakeCache.txt").write_text("test configuration")
                for name, values in features.items():
                    module = "corelib" if name.startswith("include/QtCore/") else "gui"
                    file = binary / "src" / module / Path(name).name
                    file.parent.mkdir(parents=True, exist_ok=True)
                    file.write_text(
                        "".join(
                            f"#define QT_FEATURE_{key} {value}\n" for key, value in values.items()
                        )
                    )
            if args[:2] == ["cmake", "--build"]:
                binary = Path(args[2])
                names = (
                    self.data["artifacts"]
                    if binary.name == "Release"
                    else self.data["debugArtifacts"]
                )
                for name in names:
                    if name.endswith(".h"):
                        continue
                    file = binary / name
                    file.parent.mkdir(parents=True, exist_ok=True)
                    file.write_bytes(
                        pe("x64") + b"rebuilt"
                        if name.endswith(".dll")
                        else b"rebuilt import library"
                    )

        with (
            patch.object(qt.sys, "platform", "win32"),
            patch.object(qt, "ROOT", self.root),
            patch.object(qt, "native_arch", return_value="x64"),
            patch.object(qt, "compiler_environment", return_value=self.toolchain),
            patch.object(qt, "run", side_effect=execute),
            patch.object(qt.shutil, "which", return_value=None),
            patch.object(
                qt, "prepare_vulkan_headers", return_value=self.root / "vulkan/include"
            ) as headers,
            patch.object(qt, "apply_patches") as apply,
        ):
            qt.prepare(self.prefix, debug=True)
            apply.assert_called_once()
            headers.assert_called_once()
        for args in (args for args in commands if args[:2] == ["cmake", "-S"]):
            self.assertIn("-DFEATURE_vulkan=ON", args)
            self.assertIn(f"-DVulkan_INCLUDE_DIR={(self.root / 'vulkan/include').as_posix()}", args)
        receipt = qt.validate_receipt(self.prefix, "x64", configuration="Debug")
        self.assertEqual(core.read_bytes(), pe("x64") + b"preserve official Core")
        self.assertTrue((self.prefix / "bin/Qt6Gui.dll").read_bytes().endswith(b"rebuilt"))
        self.assertTrue(
            (self.prefix / "plugins/platforms/qwindowsd.dll").read_bytes().endswith(b"rebuilt")
        )
        self.assertEqual(receipt["configurations"], ["Release", "Debug"])
        builds = [args for args in commands if args[:2] == ["cmake", "--build"]]
        self.assertEqual(len(builds), 2)
        for args in builds:
            self.assertEqual(
                args[args.index("--target") + 1 : args.index("--parallel")],
                ["Gui", "QWindowsIntegrationPlugin"],
            )
        self.assertFalse(any("--install" in args for args in commands))

    def test_feature_mirroring_preserves_private_abi_and_release_configuration(self):
        for name, text in [
            ("include/QtCore/qtcore-config.h", "#define QT_FEATURE_shared 1\n"),
            ("include/QtGui/qtgui-config.h", "#define QT_FEATURE_opengl 1\n"),
            (
                "include/QtGui/6.12.1/QtGui/private/qtgui-config_p.h",
                "#define QT_FEATURE_direct3d12 -1\n",
            ),
        ]:
            file = self.prefix / name
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_text(text)
        features = qt.feature_headers(self.prefix)
        args = qt.configure_arguments(self.root / "source", self.root / "build", features)
        self.assertIn("-DFEATURE_direct3d12=OFF", args)
        self.assertIn("-DFEATURE_opengl=ON", args)
        self.assertIn("-DCMAKE_BUILD_TYPE=Release", args)
        self.assertIn("-DFEATURE_force_debug_info=OFF", args)
        binary = self.root / "qt-build"
        for name, values in features.items():
            module = "corelib" if name.startswith("include/QtCore/") else "gui"
            output = binary / "src" / module / Path(name).name
            output.parent.mkdir(parents=True, exist_ok=True)
            output.write_text(
                "".join(f"#define QT_FEATURE_{key} {value}\n" for key, value in values.items())
            )
        self.assertEqual(qt.rebuilt_features(binary, features), features)
        with self.assertRaisesRegex(RuntimeError, "Conflicting"):
            qt.configure_arguments(
                self.root, self.root, {"a": {"opengl": "1"}, "b": {"opengl": "-1"}}
            )

    def test_sdk_validation_requires_windows_receipt_and_can_check_base_for_repair(self):
        with (
            patch.object(qt_sdk.sys, "platform", "win32"),
            patch.object(
                qt_sdk, "validate_receipt", side_effect=RuntimeError("missing backport")
            ) as check,
            patch.object(qt_sdk.subprocess, "check_output", return_value="6.12.1"),
        ):
            for name in qt_sdk.COMPONENTS:
                config = self.prefix / f"lib/cmake/Qt6{name}/Qt6{name}Config.cmake"
                config.parent.mkdir(parents=True, exist_ok=True)
                config.touch()
            webp = self.prefix / "plugins/imageformats/qwebp.dll"
            webp.parent.mkdir(parents=True)
            webp.touch()
            with self.assertRaisesRegex(RuntimeError, "missing backport"):
                qt_sdk.validate_sdk(self.prefix)
            check.assert_called_once()
            self.assertEqual(
                qt_sdk.validate_sdk(self.prefix, require_windows_patches=False),
                self.prefix.resolve(),
            )


class PatchApplicationTest(unittest.TestCase):
    def test_vulkan_headers_are_pinned_and_reject_modified_checkout(self):
        with tempfile.TemporaryDirectory(prefix="echo-vulkan-headers-") as temp:
            root = Path(temp)
            source = root / "source"
            source.mkdir()
            subprocess.run(["git", "init", "-q", str(source)], check=True)
            header = source / "include/vulkan/vulkan.h"
            header.parent.mkdir(parents=True)
            header.write_text("// Vulkan build header\n")
            subprocess.run(["git", "add", "."], cwd=source, check=True)
            subprocess.run(
                [
                    "git",
                    "-c",
                    "user.name=Test",
                    "-c",
                    "user.email=test@example.invalid",
                    "commit",
                    "-qm",
                    "headers",
                ],
                cwd=source,
                check=True,
            )
            subprocess.run(["git", "tag", "pinned"], cwd=source, check=True)
            revision = subprocess.check_output(
                ["git", "rev-parse", "HEAD"], cwd=source, text=True
            ).strip()
            workspace = root / "workspace"
            workspace.mkdir()
            data = {
                "vulkanHeaders": {"repository": str(source), "tag": "pinned", "commit": revision}
            }
            with patch.object(qt, "manifest", return_value=(data, "identity")):
                include = qt.prepare_vulkan_headers(workspace)
                self.assertEqual((include / "vulkan/vulkan.h").read_bytes(), header.read_bytes())
                self.assertEqual(qt.prepare_vulkan_headers(workspace), include)
                data["vulkanHeaders"]["commit"] = "0" * 40
                with self.assertRaisesRegex(RuntimeError, "differs"):
                    qt.prepare_vulkan_headers(workspace)
                data["vulkanHeaders"]["commit"] = revision
                (include / "vulkan/vulkan.h").write_text("modified header")
                with self.assertRaisesRegex(RuntimeError, "differs"):
                    qt.prepare_vulkan_headers(workspace)

    def test_applies_once_and_rejects_partial_or_unrelated_source_changes(self):
        with tempfile.TemporaryDirectory(prefix="echo-qt-patch-source-") as temp:
            root = Path(temp)
            source = root / "source"
            source.mkdir()
            subprocess.run(["git", "init", "-q", str(source)], check=True)
            file = source / "service.cpp"
            file.write_text("int ref = 1;\n")
            subprocess.run(["git", "add", "."], cwd=source, check=True)
            subprocess.run(
                [
                    "git",
                    "-c",
                    "user.name=Test",
                    "-c",
                    "user.email=test@example.invalid",
                    "commit",
                    "-qm",
                    "base",
                ],
                cwd=source,
                check=True,
            )
            revision = subprocess.check_output(
                ["git", "rev-parse", "HEAD"], cwd=source, text=True
            ).strip()
            before = qt.digest(file)
            diff = "".join(
                difflib.unified_diff(
                    ["int ref = 1;\n"],
                    ["int ref = count;\n"],
                    fromfile="a/service.cpp",
                    tofile="b/service.cpp",
                )
            )
            patch_file = root / "fix.patch"
            patch_file.write_text(diff)
            data = {
                "source": {"commit": revision},
                "patches": [{"file": "fix.patch"}],
                "sourceFiles": {
                    "service.cpp": {
                        "before": before,
                        "after": hashlib.sha256(b"int ref = count;\n").hexdigest(),
                    }
                },
            }
            with (
                patch.object(qt, "manifest", return_value=(data, "identity")),
                patch.object(qt, "PATCH_DIRECTORY", root),
            ):
                qt.apply_patches(source)
                qt.apply_patches(source)
                self.assertEqual(file.read_text(), "int ref = count;\n")
                file.write_text("partial edit\n")
                with self.assertRaisesRegex(RuntimeError, "partially patched"):
                    qt.apply_patches(source)
                (source / "unrelated.cpp").write_text("preserve me")
                with self.assertRaisesRegex(RuntimeError, "outside"):
                    qt.apply_patches(source)
