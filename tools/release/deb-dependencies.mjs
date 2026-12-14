export const debDependencies = Object.freeze([
  'libc6 (>= 2.35)',
  'libglib2.0-0',
  'libproxy1v5',
  // libproxy 0.5 integrates these capabilities; 0.4 needs separate plugins.
  'libproxy1v5 (>= 0.5) | libproxy1-plugin-gsettings',
  'libproxy1v5 (>= 0.5) | libproxy1-plugin-webkit',
  'libcurl4',
  // System libraries referenced by the bundled GLib, TLS and Kerberos clients.
  'libffi8',
  'libgmp10',
  'libgpg-error0',
  'libcom-err2',
  'libgl1',
  'libegl1',
  'libopengl0',
  'libwayland-client0',
  'libx11-xcb1',
  'libsm6',
  'libice6',
  'libfontconfig1',
  'libxkbcommon0',
  'libxcb1',
  'libssl3',
  // Newer Ubuntu also has an OSS shim providing libasound2; prefer real ALSA.
  'libasound2t64 | libasound2',
  'libpulse0',
  'libpipewire-0.3-0t64 | libpipewire-0.3-0',
  // The update helper calls pkexec, which depends on the polkit daemon.
  'pkexec',
]);
