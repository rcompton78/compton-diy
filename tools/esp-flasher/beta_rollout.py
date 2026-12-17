#!/usr/bin/env python3
"""
beta_rollout.py — put beta.yml's build on the beta test devices and prove it (COM-866).

Runs on the self-hosted runner after the beta Pages deploy, since the runner is on
the same LAN as the devices (the software factory's workers aren't). The devices are
listed in BETA_DEVICES, a JSON list kept in a repo *secret* so LAN hostnames stay out
of this public repo and its public run logs (a repo variable would be printed in the
step's env header):

    [{"name": "10in v3 frame", "host": "frame-office.local",
      "manifest": "espframe/manifest-guition-esp32-p4-jc8012p4a1-v3.json"}]

Each host is also masked (`::add-mask::`), and logs and the job summary show `name`
(default "device <n>") instead. Each device is driven through its stock ESPHome
web_server REST API (entity names in the URL, which the pinned ESPHome resolves even
for `internal: true` entities):

  1. wait until Pages serves the beta manifest with this run's version, and the OTA
     bin it names with the manifest's MD5 (the CDN caches each object for up to 10
     minutes, and the device would otherwise see the old one);
  2. set "Firmware: Manifest URL" to <pages>/beta/<manifest>, so the device keeps
     following beta afterwards (a test device stays on beta until it's pointed back);
  3. press "Firmware: Check for Update" and wait for "Firmware: Update" to offer it
     (UPDATE AVAILABLE: its install is a silent no-op in any other state);
  4. install, then wait for "Firmware: Version" to report the expected version.

A device whose project the branch didn't change already runs the version in its
beta manifest (the stable one) and is reported as up to date with no install, so it
proves nothing about the branch; the summary says so. Exits non-zero if any device
doesn't end up on its expected version. With no devices it warns and exits zero, so
beta still publishes without test devices. Only espframe's entity names are
supported so far; other apps need their own entities first.

    # build job, while dist/ exists: the expected versions, for the rollout job
    python3 tools/esp-flasher/beta_rollout.py --dump-versions dist
    # rollout job, after the Pages deploy
    python3 tools/esp-flasher/beta_rollout.py --devices "$BETA_DEVICES" \\
        --pages-url https://rcompton78.github.io/compton-diy/ --versions "$VERSIONS"

Stdlib only, so it runs on the runner's system python3.
"""

import argparse
import hashlib
import http.client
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

# A device resetting mid-response raises http.client errors (IncompleteRead,
# BadStatusLine) that aren't OSErrors, so urllib doesn't wrap them in URLError.
NETWORK_ERRORS = (urllib.error.URLError, http.client.HTTPException, OSError, ValueError)


class RolloutError(Exception):
    pass


def log(msg):
    print(msg, flush=True)


def http(method, url, timeout=HTTP_TIMEOUT, form=None):
    """Send a GET, or a POST (web_server actions), and return the response body.

    `form` is sent as an application/x-www-form-urlencoded body, which is how
    espframe's own settings UI sets text values: a long value in the query string
    (a manifest URL) makes the device answer 414 URI Too Long.
    """
    data = None
    headers = {}
    if method == "POST":
        data = urllib.parse.urlencode(form).encode() if form else b""
        if form:
            headers["Content-Type"] = "application/x-www-form-urlencoded"
    req = urllib.request.Request(url, method=method, data=data, headers=headers)
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return resp.read()


def get_json(url):
    """GET `url` and parse its JSON body."""
    return json.loads(http("GET", url))


def entity_url(host, domain, name, action=None, query=None):
    """web_server URL for an entity by name, e.g. /text/Firmware%3A%20Manifest%20URL/set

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
        except NETWORK_ERRORS as e:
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

    http("POST", entity_url(host, "text", MANIFEST_URL_TEXT, "set"), form={"value": manifest_url})
    wait_for(f"{label} to save the manifest URL",
             lambda: get_json(entity_url(host, "text", MANIFEST_URL_TEXT))["state"] == manifest_url,
             timeouts["reach"], timeouts["poll"], clock)
    log(f"  {label}: manifest URL set to {manifest_url}")

    if current == expected:
        return "up to date"

    def offered():
        update = get_json(entity_url(host, "update", UPDATE_ENTITY))
        return update["value"] == expected and update["state"] == "UPDATE AVAILABLE"

    http("POST", entity_url(host, "button", CHECK_BUTTON, "press"))
    wait_for(f"{label} to offer {expected} from its manifest", offered,
             timeouts["check"], timeouts["poll"], clock)
    log(f"  {label}: update to {expected} available, installing")

    http("POST", entity_url(host, "update", UPDATE_ENTITY, "install"))
    wait_for(f"{label} to report {expected} (download, flash and reboot)",
             lambda: version() == expected,
             timeouts["install"], timeouts["poll"], clock)
    return "installed"


def wait_for_pages(manifest_url, expected, timeouts, clock=time):
    """Wait until Pages (through its CDN cache) serves `expected` at `manifest_url`.

    Also waits until each OTA bin the manifest names matches its MD5: the bins'
    names don't change between versions, and the CDN caches each object on its own
    clock, so a fresh manifest can still point at a stale bin, which the device
    would download and then reject on the MD5 check.
    """
    verified = set()  # (path, md5) pairs already served correctly

    def served():
        manifest = get_json(manifest_url)
        if manifest.get("version") != expected:
            return False
        base = manifest_url.rsplit("/", 1)[0] + "/"
        for build in manifest.get("builds", []):
            ota = build.get("ota")
            if not ota or (ota["path"], ota["md5"]) in verified:
                continue
            if hashlib.md5(http("GET", base + ota["path"], timeout=120)).hexdigest() != ota["md5"]:
                return False
            verified.add((ota["path"], ota["md5"]))
        return True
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
        log("::warning::No BETA_DEVICES set: beta is published, but no device installed or verified it.")
        write_summary(args.summary, [], "No beta devices are set, so this run verified nothing on hardware.")
        return 0
    if os.environ.get("GITHUB_ACTIONS"):
        for device in devices:
            log(f"::add-mask::{device['host']}")

    versions = json.loads(args.versions) if args.versions else expected_versions(args.dist)
    beta_root = args.pages_url.rstrip("/") + "/beta/"
    rows, failed, installed, finished = [], False, 0, False
    try:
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
                installed += outcome == "installed"
                rows.append((label, manifest, expected, f"✅ {outcome}"))
                log(f"  {label}: {outcome}, running {expected}")
            except (RolloutError, KeyError, *NETWORK_ERRORS) as e:
                failed = True
                rows.append((label, manifest, expected or "-", f"❌ {e}"))
                log(f"::error::{label}: {e}")
        finished = True
    finally:
        # Even if something unexpected escapes, the devices already done are reported.
        note = None
        if finished and not failed and not installed:
            note = ("No device installed anything: every device already ran its expected version, "
                    "because its project is unchanged on this branch (so this run proves nothing "
                    "about the branch's firmware) or an earlier attempt of this run installed it.")
            log(f"::notice::{note}")
        write_summary(args.summary, rows, note)
    return 1 if failed else 0


def write_summary(path, rows, note=None):
    """Append the devices table (and an optional note) to the job summary file, if any."""
    if not path:
        return
    with open(path, "a") as f:
        f.write("## Beta devices\n\n")
        if note:
            f.write(note + "\n\n")
        if rows:
            f.write("| Device | Manifest | Version | Result |\n|---|---|---|---|\n")
            for row in rows:
                f.write("| " + " | ".join(str(c).replace("|", "\\|") for c in row) + " |\n")


if __name__ == "__main__":
    sys.exit(main())
