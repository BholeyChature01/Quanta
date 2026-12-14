// Finds quanta-engine and quanta-sim-robot: --flag, then the installed platform package
// (esbuild pattern, CLAUDE.md §3), then a dev build in ./build/.
import { createRequire } from 'node:module';
import fs from 'node:fs';
import path from 'node:path';

const require = createRequire(import.meta.url);
const SUPPORTED = new Set(['win32-x64', 'linux-x64']);

export function platformPackage(platform = process.platform, arch = process.arch) {
  return SUPPORTED.has(`${platform}-${arch}`) ? `quanta-robotics-${platform}-${arch}` : null;
}

const defaultResolvePkgDir = (pkg) => path.dirname(require.resolve(`${pkg}/package.json`));

export function findBinary(
  name,
  { flag, cwd = process.cwd(), platform = process.platform, arch = process.arch, resolvePkgDir = defaultResolvePkgDir } = {},
) {
  if (flag) return { path: path.resolve(cwd, flag), tried: [] };
  const file = name + (platform === 'win32' ? '.exe' : '');
  const tried = [];
  const pkg = platformPackage(platform, arch);
  if (pkg) {
    let dir = null;
    try {
      dir = resolvePkgDir(pkg);
    } catch {
      tried.push(`${pkg} (not installed)`);
    }
    if (dir) {
      const p = path.join(dir, 'bin', file);
      if (fs.existsSync(p)) return { path: p, tried };
      tried.push(p);
    }
  }
  const dev = path.join(cwd, 'build', ...(name === 'quanta-sim-robot' ? ['robot'] : []), file);
  if (fs.existsSync(dev)) return { path: dev, tried };
  tried.push(dev);
  return { path: null, tried };
}

export function notFoundMessage(name, tried, flagName) {
  return (
    `quanta: ${name} not found (tried: ${tried.join(', ')}). Supported: Windows x64, Linux x64 ` +
    `(npm installs quanta-robotics-<platform>-x64). In this repo, build it (CLAUDE.md §9) or pass ${flagName}.`
  );
}
