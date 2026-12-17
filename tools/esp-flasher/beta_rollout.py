#!/usr/bin/env python3
"""
beta_rollout.py — put beta.yml's build on the beta test devices and prove it (COM-866).

Runs on the self-hosted runner after the beta Pages deploy, since the runner is on
the same LAN as the devices (the software factory's workers aren't). Each device in
BETA_DEVICES, a JSON list kept in a repo variable so LAN hostnames stay out of this
public repo:

    [{"name": "10in v3 frame", "host": "frame-office.local",
      "manifest": "espframe/manifest-guition-esp32-p4-jc8012p4a1-v3.json"}]

Run logs of a public repo are public too, so each host is masked (`::add-mask::`)
and logs and the job summary show `name` (default "device <n>") instead.

is driven through its stock ESPHome web_server REST API (entity names in the URL,
which the pinned ESPHome resolves even for `internal: true` entities):

  1. wait until Pages serves the beta manifest with this run's version (the CDN
     caches for up to 10 minutes, and the device would otherwise see the old one);
  2. set "Firmware: Manifest URL" to <pages>/beta/<manifest>, so the device keeps
     following beta afterwards (a test device stays on beta until it's pointed back);
  3. press "Firmware: Check for Update" and wait for "Firmware: Update" to see it;
  4. install, then wait for "Firmware: Version" to report the expected version.

A device whose project the branch didn't change already runs the version in its
beta manifest (the stable one) and is reported as up to date with no install.
Exits non-zero if any device doesn't end up on its expected version, so a green
beta run is the proof a card's firmware runs on real hardware. Only espframe's
entity names are supported so far; other apps need their own entities first.

    # build job, while dist/ exists: the expected versions, for the rollout job
    python3 tools/esp-flasher/beta_rollout.py --dump-versions dist
    # rollout job, after the Pages deploy
    python3 tools/esp-flasher/beta_rollout.py --devices "$BETA_DEVICES" \\
        --pages-url https://rcompton78.github.io/compton-diy/ --versions "$VERSIONS"

Stdlib only, so it runs on the runner's system python3.
"""

import argparse
import json
import os
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

MANIFEST_URL_TEXT = "Firmware: Manifest URL"
CHECK_BUTTON = "Firmware: Check for Update"
UPDATE_ENTITY = "Firmware: Update"
VERSION_SENSOR = "Firmware: Version"

HTTP_TIMEOUT = 10


class RolloutError(Exception):
    pass


def log(msg):
    print(msg, flush=True)


def http(method, url, timeout=HTTP_TIMEOUT):
    """Send a GET, or a body-less POST (web_server actions), and return the response body."""
    req = urllib.request.Request(url, method=method, data=b"" if method == "POST" else None)
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return resp.read()


def get_json(url):
    """GET `url` and parse its JSON body."""
    return json.loads(http("GET", url))


def entity_url(host, domain, name, action=None, query=None):
    """web_server URL for an entity by name, e.g. /text/Firmware%3A%20Manifest%20URL/set?value=...

    `host` is a bare host[:port] (http is assumed) or a full http(s):// base URL.
    """
    base = host if host.startswith(("http://", "https://")) else f"http://{host}"
    url = f"{base.rstrip('/')}/{domain}/{urllib.parse.quote(name, safe='')}"
    if action:
        url += f"/{action}"
    if query:
        url += "?" + urllib.parse.urlencode(query)
    return url


def wait_for(what, check, timeout, interval, clock=time):
    """Call check() until it returns a truthy value; errors count as 'not yet'."""
    deadline = clock.monotonic() + timeout
    last_error = None
    while True:
        try:
            result = check()
            if result:
                return result
        except (urllib.error.URLError, OSError, ValueError) as e:
            last_error = e
        if clock.monotonic() >= deadline:
            detail = f" (last error: {last_error})" if last_error else ""
            raise RolloutError(f"timed out after {timeout}s waiting for {what}{detail}")
        clock.sleep(interval)


def expected_versions(dist_dir):
    """{"<app>/<manifest>.json": version} for every manifest beta.yml just built."""
    versions = {}
    for app in sorted(os.listdir(dist_dir)):
        app_dir = os.path.join(dist_dir, app)
        if not os.path.isdir(app_dir):
            continue
        for name in sorted(os.listdir(app_dir)):
            if name.startswith("manifest") and name.endswith(".json"):
                with open(os.path.join(app_dir, name)) as f:
                    versions[f"{app}/{name}"] = json.load(f)["version"]
    return versions


def parse_devices(text):
    """Validate BETA_DEVICES' JSON and default each entry's `name` to "device <n>"."""
    devices = json.loads(text or "[]")
    if not isinstance(devices, list):
        raise RolloutError("BETA_DEVICES must be a JSON list")
    for i, d in enumerate(devices, 1):
        if not isinstance(d, dict) or not d.get("host") or not d.get("manifest"):
            # Not the entry itself: it would print the host into the public log.
            raise RolloutError(f"BETA_DEVICES entry {i} needs host and manifest")
        d.setdefault("name", f"device {i}")
    return devices


def roll_out(device, manifest_url, expected, timeouts, clock=time):
    """Put one device on `manifest_url` and wait for it to run `expected`.

    Returns "up to date" or "installed"; raises RolloutError otherwise.
    """
    host = device["host"]
    label = device["name"]

    def version():
        return get_json(entity_url(host, "text_sensor", VERSION_SENSOR))["state"]

    current = wait_for(f"{label} to answer", version, timeouts["reach"], timeouts["poll"], clock)
    log(f"  {label}: running {current}")

    http("POST", entity_url(host, "text", MANIFEST_URL_TEXT, "set", {"value": manifest_url}))
    wait_for(f"{label} to save the manifest URL",
             lambda: get_json(entity_url(host, "text", MANIFEST_URL_TEXT))["state"] == manifest_url,
             timeouts["reach"], timeouts["poll"], clock)
    log(f"  {label}: manifest URL set to {manifest_url}")

    if current == expected:
        return "up to date"

    http("POST", entity_url(host, "button", CHECK_BUTTON, "press"))
    wait_for(f"{label} to see {expected} in its manifest",
             lambda: get_json(entity_url(host, "update", UPDATE_ENTITY))["value"] == expected,
             timeouts["check"], timeouts["poll"], clock)
    log(f"  {label}: update to {expected} available, installing")

    http("POST", entity_url(host, "update", UPDATE_ENTITY, "install"))
    wait_for(f"{label} to report {expected} (download, flash and reboot)",
             lambda: version() == expected,
             timeouts["install"], timeouts["poll"], clock)
    return "installed"


def wait_for_pages(manifest_url, expected, timeouts, clock=time):
    """Wait until Pages (through its CDN cache) serves `expected` at `manifest_url`."""
    def served():
        return get_json(manifest_url).get("version") == expected
    wait_for(f"Pages to serve {expected} at {manifest_url}", served,
             timeouts["pages"], timeouts["poll"], clock)


def main(argv=None):
    """CLI entry point; returns the process exit code (1 if any device failed)."""
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--devices", default=os.environ.get("BETA_DEVICES", ""),
                        help="JSON list of {host, manifest} (default: $BETA_DEVICES)")
    parser.add_argument("--dump-versions", metavar="DIST",
                        help="print {manifest: version} for DIST's manifests as JSON and exit")
    parser.add_argument("--pages-url", help="the Pages site root")
    parser.add_argument("--versions", help="--dump-versions' JSON: each manifest's expected version")
    parser.add_argument("--dist", help="read the expected versions from this dist dir instead")
    parser.add_argument("--summary", default=os.environ.get("GITHUB_STEP_SUMMARY"),
                        help="markdown file to append the results to")
    parser.add_argument("--pages-timeout", type=int, default=900)
    parser.add_argument("--install-timeout", type=int, default=900)
    parser.add_argument("--poll", type=int, default=10)
    args = parser.parse_args(argv)
    if args.dump_versions:
        print(json.dumps(expected_versions(args.dump_versions), separators=(",", ":")))
        return 0
    if not args.pages_url or bool(args.versions) == bool(args.dist):
        parser.error("needs --pages-url and exactly one of --versions or --dist")

    timeouts = {"pages": args.pages_timeout, "reach": 120, "check": 180,
                "install": args.install_timeout, "poll": args.poll}
    try:
        devices = parse_devices(args.devices)
    except (RolloutError, json.JSONDecodeError) as e:
        sys.exit(f"beta_rollout: {e}")
    if not devices:
        log("No BETA_DEVICES set; nothing to roll out.")
        return 0
    if os.environ.get("GITHUB_ACTIONS"):
        for device in devices:
            log(f"::add-mask::{device['host']}")

    versions = json.loads(args.versions) if args.versions else expected_versions(args.dist)
    beta_root = args.pages_url.rstrip("/") + "/beta/"
    rows, failed = [], False
    for device in devices:
        manifest = device["manifest"]
        manifest_url = beta_root + manifest
        expected = versions.get(manifest)
        label = device["name"]
        log(f"==> {label}: {manifest} -> {expected}")
        try:
            if expected is None:
                raise RolloutError(f"this build has no {manifest}")
            wait_for_pages(manifest_url, expected, timeouts)
            outcome = roll_out(device, manifest_url, expected, timeouts)
            rows.append((label, manifest, expected, f"✅ {outcome}"))
            log(f"  {label}: {outcome}, running {expected}")
        except (RolloutError, urllib.error.URLError, OSError, ValueError, KeyError) as e:
            failed = True
            rows.append((label, manifest, expected or "-", f"❌ {e}"))
            log(f"::error::{label}: {e}")

    if args.summary:
        with open(args.summary, "a") as f:
            f.write("## Beta devices\n\n| Device | Manifest | Version | Result |\n|---|---|---|---|\n")
            for row in rows:
                f.write("| " + " | ".join(str(c).replace("|", "\\|") for c in row) + " |\n")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
