# Beta: trying a branch's firmware on test devices before merge

Releases only come from `master` (`.github/workflows/release.yml`). The beta channel
lets a branch's firmware reach real hardware first, with no cable and no dev machine:
push the branch to `beta`, and `.github/workflows/beta.yml` builds it, publishes it
beside the stable site on GitHub Pages and installs it on the test devices. That's how
the software factory, whose workers have no USB and no LAN access, verifies a
firmware card on hardware.

A green beta run means every test device came back up reporting the version in its
beta manifest. It proves the branch's firmware only for a device that actually
installed something: when a device's project is unchanged on the branch, it already
runs that version and nothing is installed, and with no test devices set nothing is
checked at all. The run's summary says so in both cases.

## Putting a branch on beta

```bash
/push-to-beta            # wf plugin: holds the shared beta slot, pushes HEAD to beta
/push-to-beta --release  # when you're done testing
```

`wf:push-to-beta` force-pushes the current branch to `beta` (with `--force-with-lease`).
That starts the **Beta** workflow. Watch it with `gh run watch` or in the Actions tab.

The beta slot it holds is a lock on the machine that runs it, so it doesn't stop a
push from another machine or a factory worker. Before pushing from somewhere else,
check the Actions tab for a Beta run in progress: a second push replaces what's on
`beta` and its run queues behind the first.

Its jobs:

1. **build** (self-hosted runner): the same setup and build steps as a release
   (the shared `.github/actions/firmware-setup` action), with the same secrets.
   Beta has its own Nx cache, so a branch's builds never reach master's.
   - Projects whose code differs from the last release get version
     `<date>-beta.<run>`.
   - Every other project keeps its last release's version, so no device reinstalls
     it (it's rebuilt from the same code under that version).
   - Rebase the branch on `master` first: the run warns when the branch doesn't
     contain the last release.
2. **deploy-pages**: publishes the site. Stable stays at the root, and this build
   goes under `beta/`. It runs master's copy of `scripts/pages-assemble.sh`, not the
   branch's. If a master deploy queues behind it, the `pages` concurrency group cancels
   it and the job shows as cancelled; the master deploy publishes this build too, but
   the rollout is skipped. Use **Re-run failed jobs** once that deploy is done. (The deploy job deletes the earlier attempt's Pages upload first, so the re-run doesn't trip over two uploads with the same name.)
3. **rollout** (self-hosted runner, which is on the devices' LAN): puts each test
   device on the beta build and waits for it to report the beta version. The job summary
   has a table of each device's result; read it in the Actions tab or with
   `gh run view <run-id> --web` (`gh run view --log` shows the job's log).

Beta never creates a GitHub release, never moves the `last-release` tag and never
changes a stable manifest.

## Where beta builds live

| | Stable | Beta |
|---|---|---|
| Flasher page | `https://rcompton78.github.io/compton-diy/` | `https://rcompton78.github.io/compton-diy/beta/` |
| Manifests | `…/compton-diy/<app>/manifest*.json` | `…/compton-diy/beta/<app>/manifest*.json` |

Pages names each deploy after its commit, so `beta` must not be the exact commit master
last deployed: that deploy reports success but leaves the live site as it was, and the
rollout times out waiting for `beta/`. A feature branch never is; to try master itself on
beta, push an empty commit on top of it first.

A Pages deploy replaces the whole site. So each workflow's build saves its channel's copy
on the runner (`/hdd/compton-diy/pages/`, with `scripts/pages-assemble.sh save`), and each
deploy publishes the latest saved stable and beta builds together. A beta run can't deploy
until a master run has saved a stable copy, so after a fresh runner, run **CI** on
`master` once.

## Test devices

The test devices are listed in the repository **secret** `BETA_DEVICES` (Settings →
Secrets and variables → Actions → Secrets). It's a secret rather than a file or a
variable, so LAN hostnames stay out of this public repo and its public run logs (a
variable would be printed in the step's log header). The rollout masks each host too.
Set it as one line of JSON, for example with
`gh secret set BETA_DEVICES --body '<json>'`:

```json
[{"name": "office frame", "host": "frame-office.local", "manifest": "espframe/manifest-guition-esp32-p4-jc8012p4a1-v3.json"}]
```

- `host`: the device's address on the LAN, optionally `http://host:port`.
- `manifest`: its build's manifest, relative to the site root. Use the device's own
  `manifest-<env>.json`, never the shared `manifest.json`.
- `name`: what logs and the summary call it (default `device <n>`).

For each device, the rollout uses the stock ESPHome web server's REST API:

1. It waits until Pages serves the new manifest and its OTA binary (the CDN caches
   for up to 10 minutes), checking the binary's MD5 against the manifest.
2. It sets **Firmware: Manifest URL** to the beta manifest.
3. It presses **Firmware: Check for Update**, waits until **Firmware: Update** offers
   the expected version, then installs it.
4. It polls **Firmware: Version** until it reports the expected version.

A device whose project the branch didn't change already runs that version, so it's
reported as up to date without an install. Only espframe has these entities so far.
The other apps' manifest URLs are build constants, so they need their own support
before they can be beta devices.

A test device **stays on beta**: its Manifest URL setting keeps pointing at the beta
manifest, so its own update checks follow whatever beta holds. To move it back to
stable, open its web UI and clear **Stable Manifest URL** (Settings → Firmware →
Advanced; an empty value restores the build default), or set it to the stable
`manifest-<env>.json`. It then installs the stable build on its next check, or right
away with **Check for Update** and then **Install**.
Remove it from `BETA_DEVICES` too, or the next beta run moves it back.

## One-time setup

- The `github-pages` environment must allow deploys from `beta` as well as `master`
  (Settings → Environments → github-pages → Deployment branches).
- Set the `BETA_DEVICES` secret. Without it, beta still builds and publishes, and the
  rollout job warns that it verified nothing.

## Who can publish

Only someone with write access can push to `beta`, the same people who can push to
`master`, so beta runs on the self-hosted runner. The deploy job can republish the
stable site too (a deploy always publishes both channels), which is why it runs
master's copy of the assembly script. A writer could still change `beta.yml` itself on
the branch, so beta gives no one control of the stable site that pushing to `master`
wouldn't.
