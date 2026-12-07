import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { createHash } from 'node:crypto';
import { fileURLToPath } from 'node:url';
import {
  readWindowsQtPatch,
  verifyWindowsQtBuild,
  verifyWindowsQtStage,
  collectWindowsQtPatchNotices,
} from './qt-windows-patch.mjs';
const repository = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const hash = (file) => createHash('sha256').update(fs.readFileSync(file)).digest('hex');
function pe(arch) {
  const data = Buffer.alloc(160);
  data.write('MZ');
  data.writeUInt32LE(128, 0x3c);
  data.write('PE\0\0', 128);
  data.writeUInt16LE(arch === 'arm64' ? 0xaa64 : 0x8664, 132);
  return data;
}
function fixture(t, arch = 'x64') {
  const directory = fs.mkdtempSync(path.join(os.tmpdir(), 'echo-qt-backport-'));
  t.after(() => fs.rmSync(directory, { recursive: true, force: true }));
  const qt = path.join(directory, 'sdk');
  const build = path.join(directory, 'build');
  const stage = path.join(directory, 'stage');
  const manifestDirectory = path.join(directory, 'tools/qt/windows-vsync');
  fs.cpSync(path.join(repository, 'tools/qt/windows-vsync'), manifestDirectory, {
    recursive: true,
  });
  fs.mkdirSync(path.join(directory, 'scripts'));
  for (const file of ['qt_windows_patch.py', 'build-qt.py'])
    fs.copyFileSync(path.join(repository, 'scripts', file), path.join(directory, 'scripts', file));
  const manifestFile = path.join(manifestDirectory, 'manifest.json');
  const manifest = JSON.parse(fs.readFileSync(manifestFile));
  for (const file of manifest.artifacts) {
    fs.mkdirSync(path.dirname(path.join(qt, file)), { recursive: true });
    fs.writeFileSync(path.join(qt, file), file.endsWith('.dll') ? pe(arch) : 'Qt fixture');
  }
  manifest.sourceFiles['src/gui/rhi/qdxgivsyncservice_p.h'].after = hash(
    path.join(qt, 'include/QtGui/6.12.1/QtGui/private/qdxgivsyncservice_p.h'),
  );
  fs.writeFileSync(manifestFile, JSON.stringify(manifest));
  const identity = createHash('sha256').update(fs.readFileSync(manifestFile));
  for (const recipe of manifest.recipeFiles)
    identity.update(fs.readFileSync(path.join(directory, recipe)));
  const receipt = {
    schema: 1,
    version: manifest.version,
    arch,
    configurations: ['Release'],
    patchset: identity.digest('hex'),
    source: manifest.source,
    patches: manifest.patches,
    artifacts: Object.fromEntries(
      manifest.artifacts.map((file) => [file, hash(path.join(qt, file))]),
    ),
  };
  fs.mkdirSync(build);
  fs.writeFileSync(path.join(qt, '.echo-qtbase-vsync.json'), JSON.stringify(receipt));
  fs.writeFileSync(path.join(build, 'echo-qtbase-vsync.json'), JSON.stringify(receipt));
  fs.writeFileSync(path.join(build, 'CMakeCache.txt'), `Qt6_DIR:PATH=${qt}/lib/cmake/Qt6\n`);
  fs.mkdirSync(path.join(qt, 'lib/cmake/Qt6'), { recursive: true });
  fs.mkdirSync(path.join(qt, 'share/echomusicnext-qt-patches'), { recursive: true });
  for (const patch of manifest.patches)
    fs.copyFileSync(
      path.join(manifestDirectory, patch.file),
      path.join(qt, 'share/echomusicnext-qt-patches', patch.file),
    );
  for (const recipe of manifest.recipeFiles) {
    const target = path.join(qt, 'share/echomusicnext-qt-patches/recipe', recipe);
    fs.mkdirSync(path.dirname(target), { recursive: true });
    fs.copyFileSync(path.join(directory, recipe), target);
  }
  fs.mkdirSync(path.join(stage, 'bin/platforms'), { recursive: true });
  fs.copyFileSync(path.join(qt, 'bin/Qt6Gui.dll'), path.join(stage, 'bin/Qt6Gui.dll'));
  fs.copyFileSync(
    path.join(qt, 'plugins/platforms/qwindows.dll'),
    path.join(stage, 'bin/platforms/qwindows.dll'),
  );
  return { directory, qt, build, stage, receipt, options: { repository: directory } };
}

for (const arch of ['x64', 'arm64']) {
  test(`validates matched ${arch} build and deployed DLLs`, (t) => {
    const f = fixture(t, arch);
    const receipt = verifyWindowsQtBuild(f.build, f.qt, arch, f.options);
    verifyWindowsQtStage(f.stage, receipt);
    assert.throws(() => readWindowsQtPatch(f.qt, arch === 'x64' ? 'arm64' : 'x64', f.options));
  });
}

test('rejects an old SDK receipt and changed QtGui or qwindows in the SDK', (t) => {
  const f = fixture(t);
  for (const name of ['bin/Qt6Gui.dll', 'plugins/platforms/qwindows.dll']) {
    const file = path.join(f.qt, name);
    fs.appendFileSync(file, 'corrupt');
    assert.throws(() => readWindowsQtPatch(f.qt, 'x64', f.options), /artifact changed/);
    fs.writeFileSync(file, pe('x64'));
  }
  fs.writeFileSync(
    path.join(f.qt, '.echo-qtbase-vsync.json'),
    JSON.stringify({ ...f.receipt, patchset: 'old' }),
  );
  assert.throws(() => readWindowsQtPatch(f.qt, 'x64', f.options), /stale/);
});

test('rejects a deployment that reverted either patched DLL', (t) => {
  const f = fixture(t);
  for (const name of ['bin/Qt6Gui.dll', 'bin/platforms/qwindows.dll']) {
    const file = path.join(f.stage, name);
    fs.appendFileSync(file, 'old binary');
    assert.throws(() => verifyWindowsQtStage(f.stage, f.receipt), /Packaged/);
    fs.writeFileSync(file, pe('x64'));
  }
});

test('rejects a build from another SDK even when its version matches', (t) => {
  const f = fixture(t);
  fs.writeFileSync(
    path.join(f.build, 'echo-qtbase-vsync.json'),
    JSON.stringify({ ...f.receipt, mode: 'another-sdk' }),
  );
  assert.throws(
    () => verifyWindowsQtBuild(f.build, f.qt, 'x64', f.options),
    /different Windows Qt/,
  );
  fs.writeFileSync(path.join(f.build, 'echo-qtbase-vsync.json'), JSON.stringify(f.receipt));
  fs.writeFileSync(
    path.join(f.build, 'CMakeCache.txt'),
    `Qt6_DIR:PATH=${f.directory}/other/lib/cmake/Qt6\n`,
  );
  fs.mkdirSync(path.join(f.directory, 'other'));
  assert.throws(() => verifyWindowsQtBuild(f.build, f.qt, 'x64', f.options), /prefix differs/);
});

test('includes exact upstream patches and rebuilt binary provenance in license materials', (t) => {
  const f = fixture(t);
  const notices = path.join(f.directory, 'licenses/Qt');
  const result = collectWindowsQtPatchNotices(f.qt, notices, f.options);
  assert.equal(result.receipt, 'patches/build.json');
  assert.deepEqual(JSON.parse(fs.readFileSync(path.join(notices, result.receipt))), f.receipt);
  for (const patch of f.receipt.patches)
    assert.equal(hash(path.join(notices, 'patches', patch.file)), patch.sha256);
  assert.equal(
    hash(path.join(notices, 'patches/recipe/tools/qt/windows-vsync/Vulkan-Headers-LICENSE.txt')),
    hash(path.join(repository, 'tools/qt/windows-vsync/Vulkan-Headers-LICENSE.txt')),
  );
  fs.appendFileSync(
    path.join(f.qt, 'share/echomusicnext-qt-patches', f.receipt.patches[0].file),
    'modified',
  );
  assert.throws(() => collectWindowsQtPatchNotices(f.qt, notices, f.options), /source checksum/);
});

test('unmodified SDKs do not acquire Windows-only patch notices', (t) => {
  const f = fixture(t);
  fs.unlinkSync(path.join(f.qt, '.echo-qtbase-vsync.json'));
  assert.equal(
    collectWindowsQtPatchNotices(f.qt, path.join(f.directory, 'licenses'), f.options),
    null,
  );
});
