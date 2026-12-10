import fs from 'node:fs';
import path from 'node:path';
import crypto from 'node:crypto';
import { spawnSync } from 'node:child_process';

// Same Unicode plug-in bundle used by EchoMusic's electron-builder installer.
const url =
  'https://github.com/electron-userland/electron-builder-binaries/releases/download/nsis-resources-3.4.1/nsis-resources-3.4.1.7z';
const archiveHash =
  'Dqd6g+2buwwvoG1Vyf6BHR1b+25QMmPcwZx40atOT57gH27rkjOei1L0JTldxZu4NFoEmW4kJgZ3DlSWVON3+Q==';
const pluginHash = 'b72e9013a6204e9f01076dc38dabbf30870d44dfc66962adbf73619d4331601e';
const digest = (file, algorithm, encoding) =>
  crypto.createHash(algorithm).update(fs.readFileSync(file)).digest(encoding);
export function nsisPluginDirectory(directory) {
  const plugins = path.join(directory, 'nsis-plugins/plugins/x86-unicode');
  const file = path.join(plugins, 'StdUtils.dll');
  if (!fs.existsSync(file) || digest(file, 'sha256', 'hex') !== pluginHash)
    throw new Error('NSIS StdUtils is missing or modified; run tools/release/prepare.mjs');
  return plugins;
}
export async function prepareNsisPlugins(directory) {
  fs.mkdirSync(directory, { recursive: true });
  const archive = path.join(directory, 'nsis-resources-3.4.1.7z');
  if (!fs.existsSync(archive) || digest(archive, 'sha512', 'base64') !== archiveHash) {
    const response = await fetch(url, { signal: AbortSignal.timeout(60000) });
    if (!response.ok) throw new Error(`NSIS plug-in download failed: ${response.status}`);
    const bytes = Buffer.from(await response.arrayBuffer());
    if (crypto.createHash('sha512').update(bytes).digest('base64') !== archiveHash)
      throw new Error('NSIS plug-in archive checksum mismatch');
    fs.writeFileSync(archive, bytes);
  }
  const destination = path.join(directory, 'nsis-plugins');
  fs.mkdirSync(destination, { recursive: true });
  const result = spawnSync(
    'tar',
    ['-xf', archive, '-C', destination, 'plugins/x86-unicode/StdUtils.dll'],
    { encoding: 'utf8', windowsHide: true },
  );
  if (result.error || result.status !== 0)
    throw new Error(`Cannot extract NSIS StdUtils: ${result.error?.message || result.stderr}`);
  return nsisPluginDirectory(directory);
}
