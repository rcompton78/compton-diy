#!/usr/bin/env bash
# Builds the full GitHub Pages site from one channel's fresh build (COM-866).
#
# Pages replaces the whole site on every deploy, but two workflows publish to
# it: release.yml (stable, the site root) and beta.yml (beta, under beta/).
# So each keeps its last build on the self-hosted runner, under
# $PAGES_STATE_DIR/{stable,beta}, and every deploy ships both:
#
#   <out>/          the last stable build (dist/ of release.yml)
#   <out>/beta/     the last beta build (dist/ of beta.yml), if there is one
#
# This replaces <channel>'s saved copy with <dist-dir>, then writes <out>.
# A beta build fails when there's no saved stable copy yet (the runner has
# never run release.yml since this script landed): deploying it would publish
# a site with no stable manifests, and every device would lose its updates.
#
# Usage: scripts/pages-assemble.sh <stable|beta> <dist-dir> <out-dir>
set -euo pipefail

CHANNEL="${1:?usage: pages-assemble.sh <stable|beta> <dist-dir> <out-dir>}"
DIST="${2:?missing dist dir}"
OUT="${3:?missing out dir}"
STATE="${PAGES_STATE_DIR:-/hdd/compton-diy/pages}"

case "$CHANNEL" in
    stable|beta) ;;
    *) echo "pages-assemble: channel must be stable or beta (got '$CHANNEL')" >&2; exit 2 ;;
esac
if [ ! -f "$DIST/index.html" ]; then
    echo "pages-assemble: $DIST/index.html missing; run generate_index.py first" >&2
    exit 1
fi
if [ -e "$DIST/beta" ]; then
    echo "pages-assemble: $DIST/beta exists; it would clash with the beta channel's path" >&2
    exit 1
fi

mkdir -p "$STATE"
# One assembly at a time, so a stable and a beta run can't interleave.
exec 9>"$STATE/.lock"
flock -w 600 9

if [ "$CHANNEL" = beta ] && [ ! -f "$STATE/stable/index.html" ]; then
    echo "pages-assemble: no saved stable site in $STATE/stable." >&2
    echo "Run CI on master once (Actions > CI > Run workflow) so beta has a stable site to deploy beside." >&2
    exit 1
fi

# Swap the channel's copy in whole, so an interrupted copy never leaves a half site.
TMP="$(mktemp -d "$STATE/.$CHANNEL.XXXXXX")"
cp -a "$DIST/." "$TMP/"
rm -rf "$STATE/$CHANNEL.old"
if [ -d "$STATE/$CHANNEL" ]; then
    mv "$STATE/$CHANNEL" "$STATE/$CHANNEL.old"
fi
mv "$TMP" "$STATE/$CHANNEL"
rm -rf "$STATE/$CHANNEL.old"

rm -rf "$OUT"
mkdir -p "$OUT"
cp -a "$STATE/stable/." "$OUT/"
if [ -d "$STATE/beta" ]; then
    mkdir -p "$OUT/beta"
    cp -a "$STATE/beta/." "$OUT/beta/"
fi
echo "==> Pages site in $OUT: stable$([ -d "$STATE/beta" ] && echo " + beta/")"
