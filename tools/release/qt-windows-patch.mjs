import fs from 'node:fs';
import path from 'node:path';
import { createHash } from 'node:crypto';
import { isDeepStrictEqual } from 'node:util';
import { root } from './contract.mjs';

const receiptName = '.echo-qtbase-vsync.json';
const hash = (file) => createHash('sha256').update(fs.readFileSync(file)).digest('hex');
function peArch(file) {
  const data = fs.readFileSync(file);
  if (data.length < 64 || data.toString('ascii', 0, 2) !== 'MZ')
    throw new Error(`Invalid Qt PE binary: ${file}`);
  const offset = data.readUInt32LE(0x3c);
  if (offset + 6 > data.length || data.toString('ascii', offset, offset + 4) !== 'PE\0\0')
    throw new Error(`Invalid Qt PE header: ${file}`);
  const arch = { 0x8664: 'x64', 0xaa64: 'arm64' }[data.readUInt16LE(offset + 4)];
  if (!arch) throw new Error(`Unsupported Qt PE architecture: ${file}`);
  return arch;
}

export function readWindowsQtPatch(qt, arch, { repository = root } = {}) {
  const directory = path.join(repository, 'tools/qt/windows-vsync');
  const manifestFile = path.join(directory, 'manifest.json');
  const manifest = JSON.parse(fs.readFileSync(manifestFile, 'utf8'));
  const identity = createHash('sha256').update(fs.readFileSync(manifestFile));
  for (const recipe of manifest.recipeFiles)
    identity.update(fs.readFileSync(path.join(repository, recipe)));
  const receipt = JSON.parse(fs.readFileSync(path.join(qt, receiptName), 'utf8'));
  if (
    manifest.schema !== 1 ||
    manifest.version !== '6.12.1' ||
    receipt.schema !== 1 ||
    receipt.version !== manifest.version ||
    receipt.patchset !== identity.digest('hex') ||
    receipt.arch !== arch ||
    !isDeepStrictEqual(receipt.source, manifest.source) ||
    !isDeepStrictEqual(receipt.patches, manifest.patches) ||
    !['Release', 'Release,Debug'].includes(receipt.configurations?.join(',')) ||
    !isDeepStrictEqual(
      Object.keys(receipt.artifacts || {}).sort(),
      [
        ...manifest.artifacts,
        ...(receipt.configurations?.includes('Debug') ? manifest.debugArtifacts : []),
      ].sort(),
    )
  )
    throw new Error('Windows Qt backport receipt is stale or has the wrong architecture');
  for (const patch of manifest.patches) {
    if (
      hash(path.join(directory, patch.file)) !== patch.sha256 ||
      hash(path.join(qt, 'share/echomusicnext-qt-patches', patch.file)) !== patch.sha256
    )
      throw new Error(`Qt backport source checksum differs: ${patch.file}`);
  }
  for (const recipe of manifest.recipeFiles) {
    if (
      hash(path.join(qt, 'share/echomusicnext-qt-patches/recipe', recipe)) !==
      hash(path.join(repository, recipe))
    )
      throw new Error(`Qt backport build recipe differs: ${recipe}`);
  }
  for (const file of Object.keys(receipt.artifacts)) {
    if (hash(path.join(qt, file)) !== receipt.artifacts[file])
      throw new Error(`Windows Qt backport artifact changed: ${file}`);
  }
  for (const file of Object.keys(receipt.artifacts).filter((name) => name.endsWith('.dll'))) {
    if (peArch(path.join(qt, file)) !== arch)
      throw new Error(`Windows Qt backport PE architecture differs: ${file}`);
  }
  const header = 'include/QtGui/6.12.1/QtGui/private/qdxgivsyncservice_p.h';
  if (receipt.artifacts[header] !== manifest.sourceFiles['src/gui/rhi/qdxgivsyncservice_p.h'].after)
    throw new Error('Windows Qt private header does not match the backport');
  return receipt;
}

export function verifyWindowsQtBuild(build, qt, arch, options) {
  const receipt = readWindowsQtPatch(qt, arch, options);
  const built = JSON.parse(fs.readFileSync(path.join(build, 'echo-qtbase-vsync.json'), 'utf8'));
  if (!isDeepStrictEqual(built, receipt))
    throw new Error(
      'Build and packaging use different Windows Qt backport artifacts; reconfigure and rebuild',
    );
  const cache = fs.readFileSync(path.join(build, 'CMakeCache.txt'), 'utf8');
  const configured = /(?:^|\n)Qt6_DIR:[^=]+=([^\r\n]+)/.exec(cache)?.[1];
  if (!configured || fs.realpathSync(path.resolve(configured, '../../..')) !== fs.realpathSync(qt))
    throw new Error('Packaging Qt prefix differs from the resolved build SDK');
  return receipt;
}

export function verifyWindowsQtStage(stage, receipt) {
  for (const [source, deployed] of [
    ['bin/Qt6Gui.dll', 'bin/Qt6Gui.dll'],
    ['plugins/platforms/qwindows.dll', 'bin/platforms/qwindows.dll'],
  ]) {
    const file = path.join(stage, deployed);
    if (hash(file) !== receipt.artifacts[source] || peArch(file) !== receipt.arch)
      throw new Error(`Packaged Qt backport binary differs: ${deployed}`);
  }
}

export function collectWindowsQtPatchNotices(qt, target, { repository = root } = {}) {
  if (!fs.existsSync(path.join(qt, receiptName))) return null;
  const arch = JSON.parse(fs.readFileSync(path.join(qt, receiptName), 'utf8')).arch;
  const receipt = readWindowsQtPatch(qt, arch, { repository });
  const output = path.join(target, 'patches');
  fs.mkdirSync(output, { recursive: true });
  fs.copyFileSync(path.join(qt, receiptName), path.join(output, 'build.json'));
  fs.copyFileSync(
    path.join(repository, 'tools/qt/windows-vsync/manifest.json'),
    path.join(output, 'manifest.json'),
  );
  for (const patch of receipt.patches)
    fs.copyFileSync(
      path.join(qt, 'share/echomusicnext-qt-patches', patch.file),
      path.join(output, patch.file),
    );
  fs.cpSync(path.join(qt, 'share/echomusicnext-qt-patches/recipe'), path.join(output, 'recipe'), {
    recursive: true,
  });
  return { receipt: 'patches/build.json', manifest: 'patches/manifest.json' };
}
