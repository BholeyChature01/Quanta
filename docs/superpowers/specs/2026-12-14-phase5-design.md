# Phase 5 design: npm packaging, CI binaries, ESP32 library release

Date: 2026-12-14. Status: approved (design and the three open decisions, 2026-12-14).

## Intent

Anyone with Node ≥ 20 and a Windows or Linux x64 laptop runs `npx quanta-robotics start` outside
this repo and gets the engine, the simulated robot and the dashboard without building anything. Its
cost model fits are measured on their machine, not copied from the dev laptop. The ESP32 library
installs the normal Arduino way. The source lives on GitHub, and CI builds and tests every push.

## Goals

1. A git repository with a `.gitignore` that keeps out build trees, `node_modules`, the built
   dashboard and raw benchmark dumps (CLAUDE.md §11).
2. esbuild pattern (CLAUDE.md §3): main package `quanta-robotics` (CLI + built dashboard) plus one
   binary package per platform, `quanta-robotics-win32-x64` and `quanta-robotics-linux-x64`, each
   holding `quanta-engine` and `quanta-sim-robot`, listed as `optionalDependencies` of the main
   package with `os`/`cpu` fields so npm installs only the matching one. All packages share one
   version, starting at `0.1.0`.
3. The CLI finds binaries in this order: `--engine` / `--sim-bin` → the installed platform package →
   `./build/` (dev in this repo). A missing binary names the supported platforms and the dev build.
4. Fits are found in this order: `--fits` → `./bench/results/fits.json` (dev in this repo) → the
   per-user cache → calibrate now. Calibration runs the real benchmark sweep (all four workloads,
   `--target both`, which falls back to CPU only without a GPU; §6 rules unchanged), then `fit`, and
   writes `fits-<version>.json` in the per-user cache (`%LOCALAPPDATA%\quanta-robotics` on Windows,
   `$XDG_CACHE_HOME` or `~/.cache/quanta-robotics` on Linux). It prints progress. Measured on the dev
   laptop: sweep + fit 13 s. `quanta-robotics calibrate` redoes it (new GPU, new drivers).
5. GitHub Actions:
   - `ci.yml` on every push and PR: Windows and Ubuntu jobs build the CPU-only engine and run
     ctest + `npm test`; both jobs also build the CUDA engine (CUDA toolkit installed in the job;
     no GPU on hosted runners, so no CUDA tests run); one job compiles the ESP32 example with
     arduino-cli for `esp32:esp32:esp32cam`.
   - `release.yml` on a `v*` tag: builds the CUDA engine + sim robot per platform, stages them into
     the platform packages, builds the dashboard, `npm pack`s all three packages, zips the Arduino
     library, and attaches everything to a GitHub release.
6. Arduino library: `library.properties` gets the repo URL and the package version; the release
   carries `QuantaClient-<version>.zip` for "Add .ZIP Library".
7. Root `README.md`: what QUANTA is, quick start, robot library pointer, supported platforms,
   prior work (CLAUDE.md §13).
8. Local proof before any push: `npm pack` the main and win32 packages, install both tarballs into
   an empty folder outside the repo, run `npx quanta-robotics start --no-open` (calibrates once,
   serves the dashboard, engine runs), run it again (no calibration), run
   `npx quanta-robotics robot --sim` against it.

## Non-goals

- macOS (no CUDA; OpenMP needs libomp), linux-arm64, code signing.
- Automated publishing to npm, pushing to GitHub, or submitting to the Arduino Library Manager: those
  use the user's accounts.
- Python robot library, ROS 2 bridge.
- Changing the engine's behaviour, protocol, cost model or tunables.

## Anti-goals

- A package that works only inside this repo (today's bug).
- Shipping the dev laptop's fits as if they were measured on the user's machine.
- A calibration that bends the §6 benchmarking rules to be faster.

## Constraints

- CLAUDE.md §3: engine stays a separate process; CUDA runtime static; esbuild pattern.
- CLAUDE.md §10: CLI is plain Node ESM, no build step, minimal dependencies (no new ones).
- The engine has only been built with MSVC; Linux (gcc) is first built in CI. Fix portability
  issues where they appear, without changing behaviour.
- `OMP_WAIT_POLICY=PASSIVE` stays set by the CLI for every engine launch, calibration included.

## Approaches

| Approach | Trade-off |
| --- | --- |
| **A. esbuild pattern (chosen, CLAUDE.md §3)** | npm picks the right binary; nothing downloads at run time; two extra packages to publish. |
| B. One package with every platform's binaries | One publish, but every user downloads all binaries (CUDA static builds are large). |
| C. postinstall script downloads the binary from GitHub releases | Small package, but breaks offline and behind proxies, and `--ignore-scripts` installs. |

Fits: calibrate on first start (chosen) vs ship the dev fits as defaults (wrong numbers until online
learning catches up, against "every number from live measurements") vs require a manual calibrate
step (one more thing to know).

## Decided

- GitHub for source and CI (user, 2026-12-14).
- Platforms win32-x64 and linux-x64, both with CUDA; CPU-only fallback at run time when no GPU.
- Version 0.1.0 for all packages and the Arduino library.

- Licence: MIT for the repo, all npm packages and the Arduino library (user, 2026-12-14).
  Copyright line "QUANTA contributors" (builder's call: no author name given).
- GitHub repo: private, created by the user, who gives the URL; the remote is added and the user is asked
  before the first push. Arduino Library Manager submission waits until the repo is public; until
  then `library.properties` `url` points at the private repo and the release zip is the install path.
- npm publish: by hand. `release.yml` attaches the three `.tgz` files to the GitHub release; the
  user runs `npm publish` on the platform packages first, then the main package. No `NPM_TOKEN`.

## Left to the builder

- Exact cache folder helper, progress text, error wording.
- How the release job stages binaries (copy step, artifact passing between jobs).
- Which small result files go into `bench/results/samples/`.
