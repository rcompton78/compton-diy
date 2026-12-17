# Beta: trying a branch's firmware on test devices before merge

Releases only come from `master` (`.github/workflows/release.yml`). The beta channel
lets a branch's firmware reach real hardware first, with no cable and no dev machine:
push the branch to `beta`, and `.github/workflows/beta.yml` builds it, publishes it
beside the stable site on GitHub Pages and installs it on the test devices. A green
beta run means every test device came back up reporting the beta version. That's how
the software factory, whose workers have no USB and no LAN access, verifies a
firmware card on hardware.

## Putting a branch on beta

```bash
/push-to-beta            # wf plugin: holds the shared beta slot, pushes HEAD to beta
/push-to-beta --release  # when you're done testing
```

`wf:push-to-beta` force-pushes the current branch to `beta` (with `--force-with-lease`).
That starts the **Beta** workflow. Watch it with `gh run watch` or in the Actions tab.
Its jobs:

1. **build** (self-hosted runner): the same setup and build steps as a release
   (the shared `.github/actions/firmware-setup` action), with the same secrets.
   - Projects whose code differs from the last release get version
     `<date>-beta.<run>`.
   - Every other project keeps its last release's version, so its beta build is
     that release's build (an Nx cache hit) and nothing reinstalls it.
   - Rebase the branch on `master` first: the run warns when the branch doesn't
     contain the last release.
2. **deploy-pages**: publishes the site. Stable stays at the root, and this build
   goes under `beta/`.
3. **rollout** (self-hosted runner, which is on the devices' LAN): puts each test
   device on the beta build and waits for it to report the beta version. The job
   summary has a table of each device's result.

Beta never creates a GitHub release, never moves the `last-release` tag and never
changes a stable manifest.

## Where beta builds live

| | Stable | Beta |
|---|---|---|
| Flasher page | `https://rcompton78.github.io/compton-diy/` | `https://rcompton78.github.io/compton-diy/beta/` |
| Manifests | `…/compton-diy/<app>/manifest*.json` | `…/compton-diy/beta/<app>/manifest*.json` |

A Pages deploy replaces the whole site. So each workflow's build saves its channel's copy
on the runner (`/hdd/compton-diy/pages/`, with `scripts/pages-assemble.sh save`), and each
deploy publishes the latest saved stable and beta builds together. A beta run can't deploy
until a master run has saved a stable copy, so after a fresh runner, run **CI** on
`master` once.

## Test devices

The test devices are listed in the repository **variable** `BETA_DEVICES` (Settings →
Secrets and variables → Actions → Variables). It's a variable rather than a file, so LAN
hostnames stay out of this public repo. The rollout masks each host in the logs.

```json
[
  {"name": "10in v3 frame", "host": "immich-frame-10inch-v3.local",
   "manifest": "espframe/manifest-guition-esp32-p4-jc8012p4a1-v3.json"}
]
```

- `host`: the device's address on the LAN, optionally `http://host:port`.
- `manifest`: its build's manifest, relative to the site root. Use the device's own
  `manifest-<env>.json`, never the shared `manifest.json`.
- `name`: what logs and the summary call it (default `device <n>`).

For each device, the rollout uses the stock ESPHome web server's REST API:

1. It waits until Pages serves the new manifest (the CDN caches for up to 10 minutes).
2. It sets **Firmware: Manifest URL** to the beta manifest.
3. It presses **Firmware: Check for Update**, then installs **Firmware: Update**.
4. It polls **Firmware: Version** until it reports the expected version.

A device whose project the branch didn't change already runs that version, so it's
reported as up to date without an install. Only espframe has these entities so far.
The other apps' manifest URLs are build constants, so they need their own support
before they can be beta devices.

A test device **stays on beta**: its Manifest URL setting keeps pointing at the beta
manifest, so its own update checks follow whatever beta holds. To move it back to
stable, clear **Firmware: Manifest URL** in its web UI (an empty value restores the
build default), or set it to the stable `manifest-<env>.json`. It then installs the
stable build on its next check, or right away with **Check for Update** and Install.
Remove it from `BETA_DEVICES` too, or the next beta run moves it back.

## One-time setup

- The `github-pages` environment must allow deploys from `beta` as well as `master`
  (Settings → Environments → github-pages → Deployment branches).
- Set `BETA_DEVICES`. With it empty, beta still builds and publishes, and the rollout
  job does nothing.
