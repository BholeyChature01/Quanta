// Copies a build's binaries into packages/<platform-arch>/bin/ for npm pack (release.yml, Phase 5).
//   node scripts/stage-binaries.js <buildDir> <platform-arch>     e.g. build win32-x64
import fs from 'node:fs';
import path from 'node:path';

const [buildDir, pa] = process.argv.slice(2);
if (!buildDir || !['win32-x64', 'linux-x64'].includes(pa)) {
  console.error('usage: node scripts/stage-binaries.js <buildDir> <win32-x64|linux-x64>');
  process.exit(1);
}
const ext = pa.startsWith('win32') ? '.exe' : '';
const files = [path.join(buildDir, 'quanta-engine' + ext), path.join(buildDir, 'robot', 'quanta-sim-robot' + ext)];
const missing = files.filter((f) => !fs.existsSync(f));
if (missing.length) {
  console.error(`stage-binaries: missing ${missing.join(', ')}`);
  process.exit(1);
}
const dest = path.join(import.meta.dirname, '..', 'packages', pa, 'bin');
fs.mkdirSync(dest, { recursive: true });
for (const f of files) {
  const to = path.join(dest, path.basename(f));
  fs.copyFileSync(f, to);
  if (!ext) fs.chmodSync(to, 0o755);
  console.log(`staged ${to}`);
}
