#!/usr/bin/env bash
# Keeps the stable and beta builds on the runner and builds the Pages site from them (COM-866).
#
# Pages replaces the whole site on every deploy, but two workflows publish to
# it: release.yml (stable, the site root) and beta.yml (beta, under beta/).
# So each build job saves its dist/ here, and each deploy job assembles the
# site from whatever is saved *at deploy time*:
#
#   <out>/          the last saved stable build
#   <out>/beta/     the last saved beta build, if there is one
#
# Assembling in the deploy job (on the runner, inside the shared `pages`
# concurrency group), not when the build finishes, is what keeps a delayed
# deploy from publishing an older stable site than the last one: that would
# roll every stable device back to the older firmware.
#
# Usage:
#   scripts/pages-assemble.sh save <stable|beta> <dist-dir> [<commit>]  # build job
#   scripts/pages-assemble.sh check stable <commit>                     # before releasing
#   scripts/pages-assemble.sh site <out-dir>                            # deploy job
#
# Saving beta fails while there's no saved stable copy (the runner has never
# run release.yml since this script landed): deploying it would publish a site
# with no stable manifests, and every device would lose its updates.
#
# Saving stable with <commit> (release.yml passes $GITHUB_SHA) records it, and
# refuses a commit that isn't the saved one or a descendant of it: re-running an
# old CI run would otherwise save its older build, and the next deploy (from
# either workflow) would roll every stable device back. `check` runs only that
# test, so release.yml can stop an old re-run before it creates a release or
# moves last-release. Run both from a checkout that has master's history
# (release.yml checks out with fetch-depth 0).
set -euo pipefail

STATE="${PAGES_STATE_DIR:-/hdd/compton-diy/pages}"
die() { echo "pages-assemble: $*" >&2; exit 1; }
usage() { echo "usage: pages-assemble.sh save <stable|beta> <dist-dir> [<commit>] | check <stable|beta> <commit> | site <out-dir>" >&2; exit 2; }

# Fails unless $2 is the commit saved for channel $1, a descendant of it, or
# there's no saved commit git knows.
require_newer() {
    local channel="$1" commit="$2" saved
    [ -f "$STATE/$channel.commit" ] || return 0
    saved="$(cat "$STATE/$channel.commit")"
    if [ "$saved" != "$commit" ] && git cat-file -e "$saved^{commit}" 2>/dev/null \
        && ! git merge-base --is-ancestor "$saved" "$commit"; then
        die "refusing $commit's $channel build: the saved one is from $saved, which isn't its ancestor (a re-run of an old run?). If master's history was rewritten, delete $STATE/$channel.commit."
    fi
}

mkdir -p "$STATE"
# One save or assembly at a time, so a copy is never read half-swapped.
exec 9>"$STATE/.lock"
flock -w 600 9

case "${1:-}" in
save)
    CHANNEL="${2:-}"
    DIST="${3:-}"
    COMMIT="${4:-}"
    [ -n "$DIST" ] || usage
    case "$CHANNEL" in stable|beta) ;; *) usage ;; esac
    [ -f "$DIST/index.html" ] || die "$DIST/index.html missing; run generate_index.py first"
    [ ! -e "$DIST/beta" ] || die "$DIST/beta exists; it would clash with the beta channel's path"
    if [ "$CHANNEL" = beta ] && [ ! -f "$STATE/stable/index.html" ]; then
        die "no saved stable site in $STATE/stable. Run CI on master once (Actions > CI > Run workflow) so beta has a stable site to deploy beside."
    fi
    if [ -n "$COMMIT" ]; then
        require_newer "$CHANNEL" "$COMMIT"
    fi
    # Swap the copy in whole, so an interrupted copy never leaves a half site.
    TMP="$(mktemp -d "$STATE/.$CHANNEL.XXXXXX")"
    cp -a "$DIST/." "$TMP/"
    rm -rf "$STATE/$CHANNEL.old"
    if [ -d "$STATE/$CHANNEL" ]; then
        mv "$STATE/$CHANNEL" "$STATE/$CHANNEL.old"
    fi
    mv "$TMP" "$STATE/$CHANNEL"
    rm -rf "$STATE/$CHANNEL.old"
    if [ -n "$COMMIT" ]; then
        echo "$COMMIT" > "$STATE/$CHANNEL.commit"
    fi
    echo "==> Saved the $CHANNEL Pages build in $STATE/$CHANNEL${COMMIT:+ ($COMMIT)}"
    ;;
check)
    case "${2:-}" in stable|beta) ;; *) usage ;; esac
    [ -n "${3:-}" ] || usage
    require_newer "$2" "$3"
    echo "==> $3 is not older than the saved $2 build"
    ;;
site)
    OUT="${2:-}"
    [ -n "$OUT" ] || usage
    [ -f "$STATE/stable/index.html" ] || die "no saved stable site in $STATE/stable"
    rm -rf "$OUT"
    mkdir -p "$OUT"
    cp -a "$STATE/stable/." "$OUT/"
    if [ -d "$STATE/beta" ]; then
        mkdir -p "$OUT/beta"
        cp -a "$STATE/beta/." "$OUT/beta/"
    fi
    echo "==> Pages site in $OUT: stable$([ -d "$STATE/beta" ] && echo " + beta/")"
    ;;
*)
    usage
    ;;
esac
