"""Guard SDK switching and fail early without implicit downloads or source builds."""

import importlib.util
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import build
import qt_sdk
import start

spec = importlib.util.spec_from_file_location("echo_install_qt", ROOT / "scripts/install-qt.py")
installer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(installer)


class QtSdkTest(unittest.TestCase):
    def test_sdk_import_supports_workflow_package_and_script_entry_points(self):
        for directory, module in ((ROOT, "scripts.qt_sdk"), (ROOT / "scripts", "qt_sdk")):
            with self.subTest(module=module):
                result = subprocess.run(
                    [
                        sys.executable,
                        "-I",
                        "-c",
                        "import sys; sys.path.insert(0, sys.argv[1]); "
                        f"from {module} import preferred_prefix; print(preferred_prefix())",
                        str(directory),
                    ],
                    cwd=self.root,
                    capture_output=True,
                    text=True,
                )
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn(qt_sdk.VERSION, result.stdout)

    def test_missing_sql_driver_is_reported_before_cmake(self):
        target = self.prefix / "lib/cmake/Qt6Sql/Qt6QMimerSQLDriverPluginTargets-release.cmake"
        target.write_text(
            'IMPORTED_LOCATION_RELEASE "${_IMPORT_PREFIX}/plugins/sqldrivers/libqsqlmimer.dylib"',
            encoding="utf-8",
        )
        with patch.object(qt_sdk.subprocess, "check_output", return_value=qt_sdk.VERSION):
            with self.assertRaisesRegex(RuntimeError, "libqsqlmimer.dylib is missing"):
                qt_sdk.validate_sdk(self.prefix)
            driver = self.prefix / "plugins/sqldrivers/libqsqlmimer.dylib"
            driver.parent.mkdir(parents=True)
            driver.touch()
            self.assertEqual(qt_sdk.validate_sdk(self.prefix), self.prefix.resolve())

    def test_old_python_fails_before_sdk_queries_or_build(self):
        for version in ((3, 9, 6), (3, 11, 9)):
            with (
                self.subTest(version=version),
                patch.object(qt_sdk.sys, "version_info", version),
                patch.object(qt_sdk.subprocess, "check_output") as query,
                patch.object(build, "validate_sdk") as validate,
                patch.object(build.subprocess, "run") as commands,
            ):
                with self.assertRaisesRegex(RuntimeError, r"Python 3\.12\+ is required"):
                    qt_sdk.validate_sdk(self.prefix)
                with self.assertRaisesRegex(RuntimeError, "python3.12"):
                    build.build_app("release", self.prefix)
                query.assert_not_called()
                validate.assert_not_called()
                commands.assert_not_called()

    def test_old_python_cannot_launch_even_with_no_build(self):
        with (
            patch.object(start.sys, "version_info", (3, 9, 6)),
            patch.object(start.sys, "argv", ["start.py", "--no-build"]),
            patch.object(start, "build_app") as build_app,
            patch.object(start.subprocess, "Popen") as launch,
        ):
            with self.assertRaisesRegex(RuntimeError, "running 3.9.6"):
                start.main()
            build_app.assert_not_called()
            launch.assert_not_called()

    def setUp(self):
        guard = patch.object(qt_sdk, "validate_receipt")
        guard.start()
        self.addCleanup(guard.stop)
        directory = tempfile.TemporaryDirectory(prefix="echo-sdk-test-")
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.prefix = self.root / "kit"
        plugins = self.prefix / "plugins/imageformats"
        plugins.mkdir(parents=True)
        for filename in ("qwebp.dll", "libqwebp.dylib", "libqwebp.so"):
            (plugins / filename).touch()
        for name in qt_sdk.COMPONENTS + ("WaylandClient",):
            config = self.prefix / f"lib/cmake/Qt6{name}/Qt6{name}Config.cmake"
            config.parent.mkdir(parents=True)
            config.touch()

    def test_missing_webp_codec_is_rejected_on_every_platform(self):
        for system, filename in (
            ("win32", "qwebp.dll"),
            ("darwin", "libqwebp.dylib"),
            ("linux", "libqwebp.so"),
        ):
            with self.subTest(platform=system), patch.object(qt_sdk.sys, "platform", system):
                plugin = self.prefix / "plugins/imageformats" / filename
                plugin.unlink()
                with self.assertRaisesRegex(RuntimeError, "is missing"):
                    qt_sdk.validate_sdk(self.prefix)
                plugin.touch()

    def test_official_kits_cover_all_desktop_targets(self):
        for system, machine, expected in (
            ("linux", "x86_64", ("linux", "linux_gcc_64", "gcc_64")),
            ("linux", "aarch64", ("linux_arm64", "linux_gcc_arm64", "gcc_arm64")),
            ("darwin", "arm64", ("mac", "clang_64", "macos")),
            ("darwin", "x86_64", ("mac", "clang_64", "macos")),
            ("win32", "AMD64", ("windows", "win64_msvc2022_64", "msvc2022_64")),
            ("win32", "ARM64", ("windows_arm64", "win64_msvc2022_arm64", "msvc2022_arm64")),
        ):
            with (
                self.subTest(system=system, machine=machine),
                patch.object(qt_sdk.sys, "platform", system),
                patch.object(qt_sdk.platform, "machine", return_value=machine),
                patch.object(qt_sdk, "ROOT", self.root),
            ):
                self.assertEqual(qt_sdk.official_kit(), expected)
                qt_sdk.source_prefix().mkdir(parents=True, exist_ok=True)
                qt_sdk.official_prefix().mkdir(parents=True, exist_ok=True)
                self.assertEqual(qt_sdk.preferred_prefix(), qt_sdk.official_prefix())

    def test_linux_installs_official_archives_and_propagates_download_failure(self):
        for machine, host, arch in (
            ("x86_64", "linux", "linux_gcc_64"),
            ("aarch64", "linux_arm64", "linux_gcc_arm64"),
        ):
            for failure in (False, True):
                with (
                    self.subTest(machine=machine, failure=failure),
                    patch.object(installer.sys, "platform", "linux"),
                    patch.object(qt_sdk.platform, "machine", return_value=machine),
                    patch.object(installer, "ROOT", self.root),
                    patch.object(installer, "official_prefix", return_value=self.prefix),
                    patch.object(installer.sys, "argv", ["install-qt.py"]),
                    patch.object(
                        installer,
                        "validate_sdk",
                        side_effect=[RuntimeError("missing"), self.prefix, self.prefix],
                    ),
                    patch.object(
                        installer, "installer_python", return_value=Path("/installer/python")
                    ),
                    patch.object(installer, "run") as commands,
                ):
                    if failure:
                        commands.side_effect = subprocess.CalledProcessError(1, ["aqt"])
                        with self.assertRaises(subprocess.CalledProcessError):
                            installer.main()
                    else:
                        installer.main()
                    commands.assert_called_once()
                    command = commands.call_args.args[0]
                    self.assertEqual(command[2:7], ["install-qt", host, "desktop", "6.12.1", arch])
                    start = command.index("--archives") + 1
                    end = command.index("-k")
                    self.assertEqual(
                        command[start:end],
                        ["qtbase", "qtdeclarative", "qtsvg", "qttools", "qtwayland", "icu"],
                    )
                    self.assertIn("qtimageformats", command)

    def test_source_build_requires_explicit_opt_in(self):
        with (
            patch.object(installer.sys, "platform", "linux"),
            patch.object(installer, "source_prefix", return_value=self.prefix),
            patch.object(installer.sys, "argv", ["install-qt.py", "--source"]),
            patch.object(
                installer,
                "validate_sdk",
                side_effect=[RuntimeError("missing"), self.prefix, self.prefix],
            ),
            patch.object(installer, "installer_python") as bootstrap,
            patch.object(installer, "run") as commands,
        ):
            installer.main()
            bootstrap.assert_not_called()
            commands.assert_called_once_with([sys.executable, ROOT / "scripts/build-qt.py"])

    def test_partial_kit_rejected_before_running_tools(self):
        (self.prefix / "lib/cmake/Qt6Quick/Qt6QuickConfig.cmake").unlink()
        with patch.object(qt_sdk.subprocess, "check_output") as query:
            with self.assertRaisesRegex(RuntimeError, "Quick"):
                qt_sdk.validate_sdk(self.prefix)
            query.assert_not_called()

    def test_wrong_qt_version_cannot_configure_application(self):
        for version in ("6.8.3", "6.12.0"):
            with (
                self.subTest(version=version),
                patch.object(qt_sdk.subprocess, "check_output", return_value=version + "\n"),
                patch.object(build.subprocess, "run") as commands,
            ):
                with self.assertRaisesRegex(RuntimeError, f"Expected Qt 6.12.1, found {version}"):
                    build.build_app("release", self.prefix)
                commands.assert_not_called()

    def test_switching_sdk_clears_all_cached_module_paths(self):
        directory = self.root / "build/release"
        directory.mkdir(parents=True)
        (directory / "CMakeCache.txt").write_text(
            f"Qt6_DIR:PATH={self.root}/old-kit/lib/cmake/Qt6\n", encoding="utf-8"
        )
        with (
            patch.object(build, "ROOT", self.root),
            patch.object(qt_sdk.subprocess, "check_output", return_value="6.12.1\n"),
            patch.object(build.subprocess, "run") as commands,
        ):
            build.build_app("release", self.prefix, jobs=2)
            self.assertEqual(len(commands.call_args_list), 2)
            configure, compile_app = [call.args[0] for call in commands.call_args_list]
            self.assertEqual(configure[:4], ["cmake", "--fresh", "--preset", "release"])
            self.assertEqual(
                compile_app, ["cmake", "--build", "--preset", "release", "--parallel", "2"]
            )
            (directory / "CMakeCache.txt").write_text(
                f"Qt6_DIR:PATH={self.prefix}/lib/cmake/Qt6\n", encoding="utf-8"
            )
            commands.reset_mock()
            build.build_app("release", self.prefix, configure_only=True)
            self.assertEqual(len(commands.call_args_list), 1)
            self.assertNotIn("--fresh", commands.call_args.args[0])

    def test_distribution_actions_require_explicit_build_option(self):
        with (
            patch.object(build, "ROOT", self.root),
            patch.object(qt_sdk.subprocess, "check_output", return_value="6.12.1\n"),
            patch.object(build.subprocess, "run") as commands,
        ):
            build.build_app("release", self.prefix, configure_only=True, distribution=True)
            self.assertIn("-DECHO_DISTRIBUTION_BUILD=ON", commands.call_args.args[0])
            build.build_app("release", self.prefix, configure_only=True)
            self.assertIn("-DECHO_DISTRIBUTION_BUILD=OFF", commands.call_args.args[0])

    def test_application_target_build_keeps_test_configuration_available(self):
        with (
            patch.object(build, "ROOT", self.root),
            patch.object(qt_sdk.subprocess, "check_output", return_value="6.12.1\n"),
            patch.object(build.subprocess, "run") as commands,
        ):
            build.build_app("release", self.prefix, jobs=2, targets=("echomusicnext",))
            configure, compile_app = [call.args[0] for call in commands.call_args_list]
            self.assertNotIn("-DBUILD_TESTING=OFF", configure)
            self.assertEqual(
                compile_app,
                [
                    "cmake",
                    "--build",
                    "--preset",
                    "release",
                    "--parallel",
                    "2",
                    "--target",
                    "echomusicnext",
                ],
            )

    def test_start_builds_only_application_and_no_build_skips_compilation(self):
        executable = self.root / "build/release/app/EchoMusicNext.app/Contents/MacOS/EchoMusicNext"
        executable.parent.mkdir(parents=True)
        executable.touch()
        for no_build in (False, True):
            with (
                self.subTest(no_build=no_build),
                patch.object(start, "ROOT", self.root),
                patch.object(start.sys, "platform", "darwin"),
                patch.object(
                    start.sys, "argv", ["start.py", *(["--no-build"] if no_build else [])]
                ),
                patch.object(start, "build_app") as compile_app,
                patch.object(start.subprocess, "Popen") as launch,
            ):
                launch.return_value.wait.return_value = 0
                self.assertEqual(start.main(), 0)
                if no_build:
                    compile_app.assert_not_called()
                else:
                    compile_app.assert_called_once_with("release", None, targets=("echomusicnext",))
                self.assertEqual(launch.call_args.args[0][0], str(executable))

    def test_ffi_check_can_be_disabled_for_packaging_and_restored_for_development(self):
        with (
            patch.object(build, "ROOT", self.root),
            patch.object(qt_sdk.subprocess, "check_output", return_value="6.12.1\n"),
            patch.object(build.subprocess, "run") as commands,
        ):
            build.build_app("release", self.prefix, configure_only=True, no_ffi_check=True)
            self.assertIn("-DECHO_CHECK_FFI_HEADER=OFF", commands.call_args.args[0])
            build.build_app("release", self.prefix, configure_only=True)
            self.assertIn("-DECHO_CHECK_FFI_HEADER=ON", commands.call_args.args[0])

    def test_test_targets_are_disabled_only_when_explicitly_requested(self):
        with (
            patch.object(build, "ROOT", self.root),
            patch.object(qt_sdk.subprocess, "check_output", return_value="6.12.1\n"),
            patch.object(build.subprocess, "run") as commands,
        ):
            build.build_app("release", self.prefix, configure_only=True, no_tests=True)
            self.assertIn("-DBUILD_TESTING=OFF", commands.call_args.args[0])
            build.build_app("release", self.prefix, configure_only=True)
            self.assertFalse(
                any(arg.startswith("-DBUILD_TESTING=") for arg in commands.call_args.args[0])
            )

    def test_windows_official_install_prepares_backports_even_for_cached_base(self):
        for debug in (False, True):
            with (
                self.subTest(debug=debug),
                patch.object(installer.sys, "platform", "win32"),
                patch.object(
                    installer.sys, "argv", ["install-qt.py", *(["--debug"] if debug else [])]
                ),
                patch.object(installer, "official_prefix", return_value=self.prefix),
                patch.object(installer, "validate_sdk", return_value=self.prefix) as validate,
                patch.object(installer, "prepare_windows_patch") as prepare,
                patch.object(installer, "run") as commands,
            ):
                installer.main()
                prepare.assert_called_once_with(self.prefix, debug=debug)
                commands.assert_not_called()
                self.assertEqual(
                    validate.call_args_list[0].kwargs, {"require_windows_patches": False}
                )
                self.assertEqual(validate.call_args_list[-1].kwargs, {})

    def test_complete_cached_install_does_not_bootstrap_or_download(self):
        with (
            patch.object(installer, "official_prefix", return_value=self.prefix),
            patch.object(installer, "ROOT", self.root),
            patch.object(installer.sys, "platform", "darwin"),
            patch.object(installer.sys, "argv", ["install-qt.py"]),
            patch.object(qt_sdk.subprocess, "check_output", return_value="6.12.1\n"),
            patch.object(installer, "installer_python") as bootstrap,
            patch.object(installer, "run") as commands,
        ):
            installer.main()
            bootstrap.assert_not_called()
            commands.assert_not_called()
            self.assertTrue((self.prefix / ".echo-sdk.json").is_file())


if __name__ == "__main__":
    unittest.main()
