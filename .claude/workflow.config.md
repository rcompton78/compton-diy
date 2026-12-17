# Workflow Config

## Repository

- **Git host:** github
- **Remote:** git@github.com:rcompton78/compton-diy.git
- **Base branch:** master
- **Branch prefix:** feature/
- **Tracker:** linear

## Package Manager

- **Package manager:** pnpm

## Linear

- **Team key:** COM
- **Team ID:** f1e10efe-5164-4d71-a8b2-b16d93f1447f
- **Default label:** compton-diy
- **Area mappings:**
  - cyd-clock: COM / Cyd Clock
  - tamagotchi-plus: COM / Tamagotchi+
  - basement-lights-dashboard: COM / Basement Lights
  - espframe: COM / EspFrame
  - media-room-dashboard: COM / Mediaroom Remote

## Commands

- **Lint:** `pnpm nx affected -t lint` (no project has a `lint` target yet, so this passes doing nothing)
- **Build:** `pnpm nx affected -t build --base=origin/master`
- **Test:** `pnpm nx affected -t test --base=origin/master`

Build and Test name `origin/master` because nx's `defaultBase` is the local `master`, which goes stale
in a long-lived clone (a factory worker's, or a dev machine's), widening the affected set.

## Factory worker

The software factory works compton-diy cards (COM-788). Its worker image has none of the firmware
tooling, so `.factory/worker.json` declares it and the worker sets it up from `master` at every
start:

- PlatformIO goes in a venv at `/cache/compton-diy/factory-venv`, and a `.pth` file in the `factory`
  user's site folder lets the image's `python3` import it, since `scripts/pio.sh` runs
  `python3 -m platformio` when the checkout has no `.venv` (a card's worktree never has one), and
  the file's `path` folders come after the image's own.
- `scripts/espframe-esphome.sh version` installs the pinned ESPHome into its shared venv the first
  time (COM-492).
- `COMPTON_DIY_CACHE=/cache/compton-diy` puts every PlatformIO and ESPHome cache (COM-524) in the
  worker's cache volume, so they survive restarts and new images. The first firmware build on a new
  worker still downloads its platform and toolchain once.

So firmware cards build, with no hardware. For espframe changes, the beta channel (see Beta below)
gets the build onto a real frame without USB or LAN access. Anything beta can't prove (serial logs,
a look at the screen, other apps' devices) is left for a person, in the PR's test plan.

- **Host C++ tests need `g++`, which the image doesn't have yet.** `cyd-clock:test`
  (`apps/cyd-clock/host-tests/run.sh`) and espframe's `test:helpers` fail with `g++: not found`
  until COM-857 adds it to the worker image. Repo setup runs without root, so there's no workaround
  here.
- **No evidence step.** The repo's web UIs (espframe's web server, cyd-clock's config pages) are
  served by the firmware on a device, not by a dev server the evidence step could record.
- **Concurrent ESPHome compiles on a cold worker can race.** The shared ESPHome core's `penv` has
  no lock (see CLAUDE.md's PlatformIO wrapper note), so the first compiles on a new worker are best
  run one at a time.

## Beta

- **Command:** `/push-to-beta` (wf plugin) pushes the branch to `beta`, holding the shared beta
  slot. Release it with `/push-to-beta --release` once testing is done.
- **Pipeline:** `.github/workflows/beta.yml`, the **Beta** workflow (COM-866). It builds every
  firmware app like a release, publishes the build under `beta/` on Pages
  (`https://rcompton78.github.io/compton-diy/beta/`, with its own flasher page) and installs it on
  the test devices in the `BETA_DEVICES` repo secret.
- **What a green run proves:** every test device came back up reporting its beta manifest's
  version. That proves the branch's firmware only for a device that installed something: a device
  whose project the branch didn't change already runs that version, and with no devices set
  nothing is checked. The `rollout` job's summary lists each device and says when nothing was
  installed. Read it in the Actions tab or with `gh run view <run-id> --web` (`--log` for the job
  log); there's no need to reach the LAN.
- **The beta slot is per machine:** `/push-to-beta`'s lock doesn't see pushes from another machine
  or a factory worker, so check for a Beta run in progress first.
- **Which devices:** only espframe frames so far. A card for any other app still needs a person to
  flash and check it.
- **Rebase on master first:** beta versions are computed against the last release, so the run warns
  when the branch doesn't contain it.
- **Guide:** `docs/beta.md` (test devices, moving a frame back to stable, one-time setup).

## Open Code Review Gate

- **Enabled:** no

## PR Checks

- **Wait limit:** 15
- **Expected checks:** build
- **Expected bots:** none
- **Timeout outcome:** ready-to-merge
