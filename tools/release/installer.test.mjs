import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { root, appId } from './contract.mjs';
import { nsisPluginDirectory } from './nsis-plugins.mjs';

const tools = path.join(root, 'build/release-tools');
const compiler =
  process.env.ECHO_NSIS_MAKENSIS ||
  (process.platform === 'win32'
    ? path.join(process.env['ProgramFiles(x86)'] || 'C:/Program Files (x86)', 'NSIS/makensis.exe')
    : '');
const available = compiler && fs.existsSync(compiler);
if (process.env.ECHO_NSIS_INSTALL_TESTS === '1') {
  assert.equal(process.platform, 'win32', 'Installation tests require an isolated Windows runner');
  assert.ok(available, 'Windows installer validation requires NSIS');
}
function execute(file, args) {
  const result = spawnSync(file, args, { encoding: 'utf8', windowsHide: true, timeout: 180000 });
  assert.ifError(result.error);
  assert.equal(result.status, 0, `${file}: ${result.stdout}\n${result.stderr}`);
  return result.stdout;
}
function compile(directory, arch, runtime = {}) {
  const stage = path.join(directory, 'stage');
  fs.mkdirSync(path.join(stage, 'bin'), { recursive: true });
  // Never launched: the test exercises the real installer and uninstaller only.
  fs.writeFileSync(path.join(stage, 'bin/EchoMusicNext.exe'), 'installer-payload-fixture\n');
  const redist = runtime.file || path.join(directory, 'redist.exe');
  if (!runtime.file) fs.writeFileSync(redist, 'compile-only-runtime-fixture');
  const uninstall = path.join(directory, 'uninstall.nsh');
  fs.writeFileSync(uninstall, 'Delete "$INSTDIR\\bin\\EchoMusicNext.exe"\nRMDir "$INSTDIR\\bin"\n');
  const output = path.join(directory, `setup-${arch}.exe`);
  const definitions = {
    STAGE: stage,
    OUTPUT: output,
    VERSION: '0.1.13',
    APP_ID: appId,
    ARCH: arch,
    REDIST: redist,
    REDIST_VERSION: runtime.version || '0.0.0.0',
    UNINSTALL_FILES: uninstall,
    NSIS_PLUGINS: nsisPluginDirectory(tools),
    ICON: path.join(root, 'app/assets/icon.ico'),
    LICENSE: path.join(root, 'LICENSE'),
  };
  const prefix = process.platform === 'win32' ? '/' : '-';
  execute(compiler, [
    `${prefix}V2`,
    ...Object.entries(definitions).map(
      ([key, value]) => `${prefix}D${key}=${value.replaceAll('$', '$$')}`,
    ),
    path.join(root, 'tools/release/installer.nsi'),
  ]);
  const bytes = fs.readFileSync(output);
  assert.equal(bytes.subarray(0, 2).toString(), 'MZ');
  assert.match(bytes.toString(), /requestedExecutionLevel level="asInvoker"/);
  return output;
}
for (const arch of ['x64', 'arm64'])
  test(
    `production NSIS installer compiles for ${arch} with a standard-user manifest`,
    { skip: !available },
    () => {
      const directory = fs.mkdtempSync(path.join(os.tmpdir(), 'echo-nsis-compile-'));
      try {
        compile(directory, arch);
      } finally {
        fs.rmSync(directory, { recursive: true, force: true });
      }
    },
  );

test('packaging rejects a modified or missing installer plug-in', () => {
  const directory = fs.mkdtempSync(path.join(os.tmpdir(), 'echo-nsis-integrity-'));
  try {
    assert.throws(() => nsisPluginDirectory(directory), /missing or modified/);
    const plugins = path.join(directory, 'nsis-plugins/plugins/x86-unicode');
    fs.mkdirSync(plugins, { recursive: true });
    fs.writeFileSync(path.join(plugins, 'StdUtils.dll'), 'modified plug-in');
    assert.throws(() => nsisPluginDirectory(directory), /missing or modified/);
  } finally {
    fs.rmSync(directory, { recursive: true, force: true });
  }
});

test(
  'Windows silent installation, upgrade, registry scope, write failure and uninstallation',
  {
    skip: process.platform !== 'win32' || process.env.ECHO_NSIS_INSTALL_TESTS !== '1' || !available,
  },
  () => {
    const directory = fs.mkdtempSync(path.join(os.tmpdir(), 'echo-nsis-install-'));
    try {
      const arch = process.arch === 'arm64' ? 'arm64' : 'x64';
      const runtime = {
        file: path.join(tools, `vc_redist.${arch}.exe`),
        version: JSON.parse(fs.readFileSync(path.join(tools, `vc_redist.${arch}.json`))).version,
      };
      const installer = compile(directory, arch, runtime);
      console.log(
        execute('powershell.exe', [
          '-NoProfile',
          '-NonInteractive',
          '-ExecutionPolicy',
          'Bypass',
          '-File',
          path.join(root, 'tools/release/installer.integration.ps1'),
          '-Installer',
          installer,
          '-TestDirectory',
          directory,
          '-AppId',
          appId,
        ]),
      );
    } finally {
      fs.rmSync(directory, { recursive: true, force: true });
    }
  },
);
