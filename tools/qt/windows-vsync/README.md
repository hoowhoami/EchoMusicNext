# Qt 6.12.1 Windows DXGI backports

The two patches are unmodified upstream QtBase commits, applied in manifest order:

- [258593995f7e433276f8ff48142830de1764ad48](https://github.com/qt/qtbase/commit/258593995f7e433276f8ff48142830de1764ad48), fixing QTBUG-152049.
- [e0af0200ffbb30e926d0f0c586599cc1ffcf786a](https://github.com/qt/qtbase/commit/e0af0200ffbb30e926d0f0c586599cc1ffcf786a), fixing QTBUG-152348.

Base source: [QtBase 5af1a37e31a869cd6eb8a73d82e2c71a450e6634](https://github.com/qt/qtbase/tree/5af1a37e31a869cd6eb8a73d82e2c71a450e6634), the peeled v6.12.1 release tag. The manifest records original patch bytes and before/after source checksums, including upstream tests. Preserve upstream authorship, copyright and licensing. Modified Qt source files retain their upstream license expressions; the added Qt test is LicenseRef-Qt-Commercial OR GPL-3.0-only.

On Windows, `python scripts/install-qt.py` downloads the official SDK, mirrors its Core/Gui feature configuration, and builds only `Gui` and `QWindowsIntegrationPlugin` plus their QtBase prerequisites. It replaces QtGui, its import library, qwindows, and the matching private service header. It does not install the other locally built QtBase dependencies or rebuild QtQml/QtQuick/Multimedia. macOS/Linux retain official binaries.

When the official SDK enables Vulkan, the component build fetches the manifest-pinned Khronos Vulkan-Headers checkout and passes its include directory to Qt's configuration. Only headers are required; no Vulkan SDK tools, loader library, or runtime are installed. The revision and clean source tree are checked before use, and the dependency notices accompany the build recipe. The dependency identity participates in the SDK receipt and cache key.

The SDK receipt `.echo-qtbase-vsync.json` records the base revision, patch hashes, architecture, toolchain, feature configuration and installed artifact hashes. Build configuration and packaging validate it; packaged DLLs must match the configured SDK. Distribution materials include the original patches and build receipt under `licenses/deployment/Qt/patches/`.

The release pipeline caches the validated SDK by patch/recipe/toolchain identity. Application builds never compile Qt implicitly. Close any application using this SDK before preparing it: Windows will reject replacement of an in-use DLL. Interrupted preparation leaves an invalid/missing receipt and must be repaired with `install-qt.py` before building.

Debug is opt-in: `python scripts/install-qt.py --debug` prepares the matching Debug GUI/QPA binaries as well. CMake rejects Debug configurations until those artifacts are attested; the default release cache does not build or retain a Qt Debug tree. Custom official prefixes can be prepared with `python scripts/qt_windows_patch.py --prefix <kit>` (add `--configuration Debug` on demand).
