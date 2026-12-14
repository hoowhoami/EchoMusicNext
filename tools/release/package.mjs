import fs from 'node:fs';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { verifyStage } from './verify-stage.mjs';
import { nsisPluginDirectory } from './nsis-plugins.mjs';
import { debDependencies } from './deb-dependencies.mjs';
import { collectLicenses } from './licenses.mjs';
import { verifyQtDeployment } from './qt-licenses.mjs';
import { thinMacosBinaries } from './macos-architecture.mjs';
import { deployIcu, verifyIcuDeployment } from './icu.mjs';
import { prepareQtDeployment, verifyLayerShellDeployment } from './qt-deployment.mjs';
import { verifyWindowsQtBuild, verifyWindowsQtStage } from './qt-windows-patch.mjs';
import {
  root,
  appId,
  matrix,
  releaseVersion,
  assetName,
  writeManifest,
  verifyReleaseBuild,
} from './contract.mjs';
const options = Object.fromEntries(
  process.argv.slice(2).map((value) => {
    const [key, ...rest] = value.replace(/^--/, '').split('=');
    return [key, rest.join('=')];
  }),
);
const platform = { win32: 'Windows', darwin: 'macOS', linux: 'Linux' }[process.platform];
const arch = options.arch || { x64: 'x64', arm64: 'arm64' }[process.arch];
const smoke = Object.hasOwn(options, 'smoke-test');
if (!matrix.some((item) => item.platform === platform && item.arch === arch))
  throw new Error('Unsupported package platform');
const version = releaseVersion();
const build = path.resolve(root, options.build || 'build/release');
const output = path.resolve(root, options.out || 'build/packages');
const qt = path.resolve(options.qt || '');
if (
  !options.qt ||
  !build.startsWith(root + path.sep + 'build' + path.sep) ||
  !output.startsWith(root + path.sep + 'build' + path.sep)
)
  throw new Error('Build and output must be managed build directories; --qt is required');
const staging = path.join(build, 'package-staging');
verifyReleaseBuild(build, version);
const windowsQtPatch = platform === 'Windows' ? verifyWindowsQtBuild(build, qt, arch) : null;
fs.rmSync(staging, { recursive: true, force: true });
fs.mkdirSync(staging, { recursive: true });
fs.mkdirSync(output, { recursive: true });
function run(command, args, extras = {}) {
  console.log('+', command, ...args);
  const result = spawnSync(command, args, {
    cwd: root,
    stdio: 'inherit',
    ...extras,
    env: { ...process.env, ...extras.env },
  });
  if (result.error) throw result.error;
  if (result.status !== 0) throw new Error(`${command} failed (${result.status})`);
}
function name(kind) {
  return path.join(output, assetName(version, platform, arch, kind));
}
function keepSqliteDriver(directory, sqlite) {
  if (!fs.existsSync(path.join(directory, sqlite)))
    throw new Error(`Qt SQLite driver is missing: ${path.join(directory, sqlite)}`);
  for (const file of fs.readdirSync(directory)) {
    if (file !== sqlite) fs.rmSync(path.join(directory, file), { recursive: true });
  }
}
const stage =
  platform === 'Linux' ? path.join(staging, 'AppDir/usr') : path.join(staging, 'install');
run('cmake', ['--install', build, '--prefix', stage, '--config', 'Release']);
const licenseDirectory =
  platform === 'macOS'
    ? path.join(stage, 'EchoMusicNext.app/Contents/Resources/licenses')
    : path.join(stage, 'share/echomusicnext/licenses');
collectLicenses(licenseDirectory, qt, version);
const icuFiles = deployIcu(build, stage, platform, arch, licenseDirectory);
const deploymentTools = prepareQtDeployment(
  qt,
  path.join(staging, 'qt-deployment'),
  platform,
  path.join(root, 'build/layer-shell-qt/prefix'),
);
if (platform === 'macOS') {
  const app = path.join(stage, 'EchoMusicNext.app');
  const platforms = path.join(app, 'Contents/PlugIns/platforms');
  fs.mkdirSync(platforms, { recursive: true });
  fs.copyFileSync(
    path.join(qt, 'plugins/platforms/libqoffscreen.dylib'),
    path.join(platforms, 'libqoffscreen.dylib'),
  );
  run(deploymentTools.macdeployqt, [
    app,
    `-qmldir=${path.join(root, 'modules')}`,
    `-qmlimport=${path.join(build, 'qml')}`,
    `-executable=${path.join(app, 'Contents/Helpers/echo-theme-image-worker')}`,
    `-executable=${path.join(app, 'Contents/Helpers/echo-plugin-asset-worker')}`,
    `-executable=${path.join(app, 'Contents/Helpers/echo-update-helper')}`,
    `-executable=${path.join(app, 'Contents/Helpers/crashpad_handler')}`,
    '-always-overwrite',
    '-no-codesign',
  ]);
  keepSqliteDriver(path.join(app, 'Contents/PlugIns/sqldrivers'), 'libqsqlite.dylib');
  // The official macOS SDK ships universal Qt/FFmpeg libraries. Thin the
  // deployed copy before signing, without changing the reusable SDK.
  console.log('macOS architecture:', arch, thinMacosBinaries(app, arch));
  run('codesign', [
    '--force',
    '--deep',
    '--sign',
    '-',
    '--options',
    'runtime',
    '--entitlements',
    path.join(root, 'tools/release/entitlements.mac.plist'),
    app,
  ]);
  run('codesign', ['--verify', '--deep', '--strict', app]);
  verifyQtDeployment(stage, licenseDirectory);
  verifyIcuDeployment(icuFiles);
  verifyStage(stage, platform, arch, { smoke });
  fs.symlinkSync('/Applications', path.join(stage, 'Applications'));
  run('hdiutil', [
    'create',
    '-volname',
    'EchoMusicNext',
    '-srcfolder',
    stage,
    '-ov',
    '-format',
    'UDZO',
    name('dmg'),
  ]);
  run('hdiutil', ['verify', name('dmg')]);
  run('ditto', ['-c', '-k', '--sequesterRsrc', '--keepParent', app, name('zip')]);
} else if (platform === 'Windows') {
  run(path.join(qt, 'bin/windeployqt.exe'), [
    '--release',
    '--no-compiler-runtime',
    '--skip-plugin-types',
    'sqldrivers',
    '--qmldir',
    path.join(root, 'modules'),
    '--qmlimport',
    path.join(build, 'qml'),
    '--dir',
    path.join(stage, 'bin'),
    path.join(stage, 'bin/EchoMusicNext.exe'),
    path.join(stage, 'bin/echo-plugin-asset-worker.exe'),
  ]);
  fs.copyFileSync(
    path.join(qt, 'plugins/platforms/qoffscreen.dll'),
    path.join(stage, 'bin/platforms/qoffscreen.dll'),
  );
  const sqlite = path.join(stage, 'bin/sqldrivers');
  fs.mkdirSync(sqlite, { recursive: true });
  fs.copyFileSync(
    path.join(qt, 'plugins/sqldrivers/qsqlite.dll'),
    path.join(sqlite, 'qsqlite.dll'),
  );
  verifyWindowsQtStage(stage, windowsQtPatch);
  verifyQtDeployment(stage, licenseDirectory);
  verifyIcuDeployment(icuFiles);
  verifyStage(stage, platform, arch, { smoke });
  const redist = path.join(root, `build/release-tools/vc_redist.${arch}.exe`);
  const redistVersion = JSON.parse(
    fs.readFileSync(path.join(root, `build/release-tools/vc_redist.${arch}.json`)),
  ).version;
  const nsis =
    options.nsis ||
    path.join(process.env['ProgramFiles(x86)'] || 'C:/Program Files (x86)', 'NSIS/makensis.exe');
  const define = (key, value) => `/D${key}=${value.replaceAll('$', '$$')}`;
  const uninstall = path.join(staging, 'uninstall-files.nsh');
  const directories = [],
    deletions = [];
  function uninstallFiles(directory) {
    for (const entry of fs.readdirSync(directory, { withFileTypes: true })) {
      const file = path.join(directory, entry.name);
      const relative = path.relative(stage, file).split(path.sep).join('\\').replaceAll('$', '$$');
      if (entry.isDirectory()) {
        uninstallFiles(file);
        directories.push(`RMDir "$INSTDIR\\${relative}"`);
      } else deletions.push(`Delete "$INSTDIR\\${relative}"`);
    }
  }
  uninstallFiles(stage);
  fs.writeFileSync(uninstall, [...deletions, ...directories].join('\n') + '\n');
  run(nsis, [
    define('STAGE', stage),
    define('OUTPUT', name('nsis')),
    define('VERSION', version),
    define('APP_ID', appId),
    define('ARCH', arch),
    define('REDIST', redist),
    define('REDIST_VERSION', redistVersion),
    define('UNINSTALL_FILES', uninstall),
    define('NSIS_PLUGINS', nsisPluginDirectory(path.join(root, 'build/release-tools'))),
    define('ICON', path.join(root, 'app/assets/icon.ico')),
    define('LICENSE', path.join(root, 'LICENSE')),
    path.join(root, 'tools/release/installer.nsi'),
  ]);
} else {
  const appdir = path.dirname(stage),
    marker = path.join(stage, 'share/echomusicnext/package-type');
  fs.mkdirSync(path.dirname(marker), { recursive: true });
  fs.writeFileSync(marker, 'appimage\n');
  const linuxdeploy = path.resolve(options.linuxdeploy || path.join(build, 'linuxdeploy.AppImage'));
  run(
    linuxdeploy,
    [
      '--appdir',
      appdir,
      '--executable',
      path.join(stage, 'bin/EchoMusicNext'),
      '--executable',
      path.join(stage, 'bin/echo-theme-image-worker'),
      '--executable',
      path.join(stage, 'bin/echo-plugin-asset-worker'),
      '--executable',
      path.join(stage, 'bin/echo-update-helper'),
      '--executable',
      path.join(stage, 'bin/crashpad_handler'),
      '--library',
      path.join(stage, 'lib/libecho_ffi.so'),
      '--library',
      path.join(stage, 'lib/libLayerShellQtInterface.so.6'),
      '--plugin',
      'qt',
      '--output',
      'appimage',
    ],
    {
      cwd: output,
      env: {
        ...process.env,
        QMAKE: deploymentTools.qmake,
        QML_SOURCES_PATHS: path.join(root, 'modules'),
        QML_MODULES_PATHS: path.join(build, 'qml'),
        EXTRA_PLATFORM_PLUGINS: 'libqwayland.so;libqoffscreen.so',
        EXTRA_QT_MODULES: 'waylandcompositor',
        APPIMAGE_EXTRACT_AND_RUN: '1',
        OUTPUT: name('appimage'),
        LD_LIBRARY_PATH: [
          path.join(stage, 'lib'),
          path.join(qt, 'lib'),
          process.env.LD_LIBRARY_PATH || '',
        ]
          .filter(Boolean)
          .join(':'),
      },
    },
  );
  if (!fs.existsSync(name('appimage'))) throw new Error('AppImage output missing');
  verifyLayerShellDeployment(stage);
  verifyQtDeployment(stage, licenseDirectory);
  verifyIcuDeployment(icuFiles);
  verifyStage(stage, platform, arch, { smoke });
  const osArch = arch === 'x64' ? 'x86_64' : 'aarch64';
  const match = /^([0-9.]+)(?:-(.*))?$/.exec(version.split('+')[0]);
  const [, base, prerelease] = match;
  for (const kind of ['deb', 'rpm', 'pacman', 'tar']) {
    const pkgroot = path.join(staging, kind),
      privateRoot = path.join(pkgroot, 'opt/echomusicnext');
    // Keep AppDir symlinks verbatim. Without this, Node rewrites their
    // relative targets into absolute paths on the build machine, breaking
    // AppRun.wrapped in every installed copy.
    fs.cpSync(appdir, privateRoot, {
      recursive: true,
      dereference: false,
      verbatimSymlinks: true,
    });
    fs.writeFileSync(path.join(privateRoot, 'usr/share/echomusicnext/package-type'), kind + '\n');
    const shared = path.join(pkgroot, 'usr/share');
    fs.mkdirSync(shared, { recursive: true });
    for (const directory of ['applications', 'icons', 'mime']) {
      const source = path.join(stage, 'share', directory);
      if (fs.existsSync(source))
        fs.cpSync(source, path.join(shared, directory), { recursive: true });
    }
    fs.mkdirSync(path.join(pkgroot, 'usr/bin'), { recursive: true });
    // AppRun derives its directory from $0, so a symlink in /usr/bin would
    // make it look for apprun-hooks and AppRun.wrapped under /usr/bin.
    const launcher = path.join(pkgroot, 'usr/bin/EchoMusicNext');
    fs.writeFileSync(launcher, '#!/bin/sh\nexec /opt/echomusicnext/AppRun "$@"\n');
    fs.chmodSync(launcher, 0o755);
    if (kind === 'tar') {
      run('tar', ['-czf', name(kind), '-C', path.join(pkgroot, 'opt'), 'echomusicnext']);
      continue;
    }
    const packageVersion =
      kind === 'deb'
        ? base + (prerelease ? '~' + prerelease : '')
        : kind === 'pacman'
          ? base + (prerelease ? 'pre.' + prerelease.replaceAll('-', '.') : '')
          : base;
    const iteration = kind === 'rpm' && prerelease ? '0.' + prerelease.replaceAll('-', '.') : '1';
    const dependencies =
      kind === 'deb'
        ? debDependencies
        : kind === 'rpm'
          ? [
              'glibc >= 2.35',
              'glib2',
              'libproxy',
              'libcurl',
              'mesa-libGL',
              'fontconfig',
              'libxkbcommon',
              'libxcb',
              'libSM',
              'libICE',
              'openssl-libs',
              'alsa-lib',
              'pulseaudio-libs',
              'pipewire-libs',
              'polkit',
            ]
          : [
              'glibc>=2.35',
              'glib2',
              'libproxy',
              'curl',
              'libglvnd',
              'fontconfig',
              'libxkbcommon',
              'libxcb',
              'libsm',
              'libice',
              'openssl',
              'alsa-lib',
              'libpulse',
              'libpipewire',
              'polkit',
            ];
    run('fpm', [
      '--force',
      '-s',
      'dir',
      '-t',
      kind,
      '--name',
      'echomusicnext',
      '--version',
      packageVersion,
      ...(kind === 'deb' ? [] : ['--iteration', iteration]),
      '--architecture',
      kind === 'deb' ? (arch === 'x64' ? 'amd64' : 'arm64') : osArch,
      '--license',
      'GPL-3.0-only',
      '--url',
      'https://github.com/hoowhoami/EchoMusicNext',
      '--maintainer',
      'hoowhoami',
      '--description',
      'EchoMusicNext native desktop music player',
      '--package',
      name(kind),
      '--chdir',
      pkgroot,
      ...(kind === 'pacman' ? ['--pacman-compression', 'zstd'] : []),
      ...dependencies.flatMap((dependency) => ['--depends', dependency]),
      '.',
    ]);
  }
}
await writeManifest(output, version, platform, arch);
console.log(`Packaged ${platform}/${arch} ${version}`);
