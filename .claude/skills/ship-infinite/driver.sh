#!/usr/bin/env bash
# Driver for the ship-infinite skill: verify -> review -> commit -> push ->
# build DMG -> deploy via website/assets -> node-doc-change check -> cleanup.
# Run from the repo root, or this script will cd there itself.
set -uo pipefail

ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
cd "$ROOT"

STEP="${1:-all}"

# ---------------------------------------------------------------- verify ---
step_verify() {
    echo "==> verify: running run-infinite-hygiene"
    if [ -x .claude/skills/run-infinite-hygiene/driver.sh ]; then
        .claude/skills/run-infinite-hygiene/driver.sh "${@:2}"
    else
        echo "    run-infinite-hygiene driver not found, doing a plain build instead"
        python3 scripts/ibuild.py run -- cmake --build build -j"$(python3 scripts/ibuild.py jobs 2>/dev/null || echo 2)"
    fi
}

# ----------------------------------------------------------------- review ---
step_review() {
    echo "==> review: uncommitted changes"
    if git diff --quiet && git diff --cached --quiet && [ -z "$(git status --porcelain --untracked-files=all)" ]; then
        echo "    working tree clean, nothing to review"
        return 1
    fi
    echo "--- git status ---"
    git status --short
    echo "--- git diff (staged + unstaged) ---"
    git --no-pager diff HEAD
    return 0
}

# ----------------------------------------------------------------- commit ---
step_commit() {
    local msg="${1:?commit message required}"
    echo "==> commit"
    git add -A
    if git diff --cached --quiet; then
        echo "    nothing staged, skipping commit"
        return 1
    fi
    git commit -m "$msg"
}

# ------------------------------------------------------------------- push ---
step_push() {
    echo "==> push"
    git push
}

# --------------------------------------------------------------- nodediff ---
# Reports node-catalog lines (REGISTER_NODE calls + the two help-text tables
# in src/main.cpp and src/app/) that were added, removed, or changed between two refs.
# Usage: nodediff <base-ref> [head-ref=HEAD]
step_nodediff() {
    local base="${1:?base ref required, e.g. origin/main or a commit before your change}"
    local head="${2:-HEAD}"
    echo "==> nodediff: $base..$head (src/main.cpp + src/app node tables)"
    local pattern='REGISTER_NODE\(|^\s*\{ ".*", ".*" \},?\s*$'
    local changed
    changed=$(git diff -U0 "$base" "$head" -- src/main.cpp src/app \
        | grep -E '^[+-]' | grep -v '^[+-][+-][+-]' \
        | grep -E "$pattern" || true)
    if [ -z "$changed" ]; then
        echo "    no node-catalog or help-text lines changed — manual likely doesn't need an update"
        return 1
    fi
    echo "    node-relevant lines changed in src/main.cpp / src/app:"
    echo "$changed" | sed 's/^/    /'
    echo
    echo "    ACTION NEEDED: review these against Infinite_Node_Reference_Manual.pdf"
    echo "    (manually maintained, not generated — this skill will not edit the PDF)."
    return 0
}

# ------------------------------------------------------------- ci helpers ---
# The successful Build run for an exact commit, from ANY branch. A bugfix/ or feature/ push
# that went green and was then fast-forwarded into main is the same commit, so its run is
# the proof; requiring a second run on main only repeated the whole matrix (30+ minutes).
ci_run_for_head() {
    gh run list --workflow=build.yml --status success --json databaseId,headSha --limit 60 \
        --jq "[.[] | select(.headSha == \"$1\")][0].databaseId" 2>/dev/null
}

# Refuses to release a commit CI has not passed. Override only with SHIP_INFINITE_SKIP_CI_GATE=1.
step_ci_gate() {
    local sha run_id
    sha=$(git rev-parse HEAD)
    run_id=$(ci_run_for_head "$sha")
    if [ -z "$run_id" ] || [ "$run_id" = "null" ]; then
        echo "    !! no successful Build run for HEAD $sha"
        echo "    !! Push the branch, wait for every job to go green, fast-forward main to that same commit."
        echo "    !! (A commit made after the green run, even docs-only, needs its own run.)"
        echo "    !! Set SHIP_INFINITE_SKIP_CI_GATE=1 to override."
        [ "${SHIP_INFINITE_SKIP_CI_GATE:-}" = "1" ] && { echo "    SHIP_INFINITE_SKIP_CI_GATE=1 set - proceeding"; return 0; }
        return 1
    fi
    echo "    Build run $run_id is green for HEAD - ok"
}

# After every upload: the release must hold the DMG, both Windows zips and the AppImage, and the
# buyer installers (Infinite.pkg, Infinite-Setup-windows-x64.exe, Infinite-linux-x86_64.tar.gz).
# The release-windows / release-linux steps are best-effort and print a warning on a miss;
# this is the loud check that a release is not missing a platform. Usage: verify-assets <tag>
step_verify_assets() {
    local tag="${1:?tag required}" names missing=0 want
    names=$(gh release view "$tag" --json assets -q '.assets[].name' 2>/dev/null)
    for want in "Infinite.dmg" "Infinite.pkg" "Infinite-windows-x64.zip" "Infinite-windows-ARM64.zip" "Infinite-x86_64.AppImage" \
                "Infinite-Setup-windows-x64.exe" "Infinite-linux-x86_64.tar.gz"; do
        if printf '%s\n' "$names" | grep -qx "$want"; then
            echo "    ok       $want"
        else
            echo "    MISSING  $want"
            missing=1
        fi
    done
    [ "$missing" = "0" ] || { echo "    !! release $tag is missing assets above"; return 1; }
}

# ----------------------------------------------------------------- release ---
# Builds the universal Release .app + DMG via package.sh, which also copies
# the DMG into website/assets/Infinite.dmg. Slow (minutes, two-arch build).
# Then re-uploads the same DMG onto the latest GitHub Release as an asset -
# the website and the Releases page are two independent distribution
# points (a `git push` deploys the site; it does not touch a release's
# attached files), and a rebuild here means both need the new binary or the
# Releases page silently goes stale. Requires `gh` to be authenticated;
# skipped with a warning (not a hard failure - the website deploy is the
# part `commit`/`push` still cover) if it isn't.
step_release() {
    echo "==> release: checking INFINITE_VERSION in CMakeLists.txt against the target tag"
    local cmake_version
    cmake_version=$(sed -n 's/^set(INFINITE_VERSION "\([0-9.]*\)")$/\1/p' CMakeLists.txt | head -1)
    local target_tag
    target_tag=$(gh release view --json tagName -q .tagName 2>/dev/null || true)
    if [ -n "$target_tag" ] && [ "v$cmake_version" != "$target_tag" ] && [ "$cmake_version" != "$target_tag" ]; then
        echo "    !! CMakeLists.txt INFINITE_VERSION is \"$cmake_version\" but the latest GitHub"
        echo "    !! Release tag is \"$target_tag\" - the build's baked-in version (bundle version,"
        echo "    !! Windows .rc VERSIONINFO, and the in-app update checker's self-identification)"
        echo "    !! would not match what you're shipping, and the update checker will nag users"
        echo "    !! who are already current. Bump INFINITE_VERSION (and INFINITE_VERSION_RC right"
        echo "    !! below it) in CMakeLists.txt to match, commit, then re-run release."
        echo "    !! Set SHIP_INFINITE_SKIP_VERSION_CHECK=1 to override and build anyway."
        if [ "${SHIP_INFINITE_SKIP_VERSION_CHECK:-}" != "1" ]; then
            return 1
        fi
        echo "    SHIP_INFINITE_SKIP_VERSION_CHECK=1 set - proceeding anyway"
    else
        echo "    INFINITE_VERSION ($cmake_version) matches target tag ($target_tag) - ok"
    fi

    echo "==> release: version must be above every published release (scripts/release_version_gate.py)"
    if ! python3 scripts/release_version_gate.py; then
        echo "    !! A lower version than one already out means users with the old copy keep opening patches in it"
        echo "    !! (v0.4.25 did this to v0.4.3..v0.4.7). Bump INFINITE_VERSION above it. No override."
        return 1
    fi

    echo "==> release: CI must be green for this exact commit (scripts: ci_run_for_head)"
    step_ci_gate || return 1

    echo "==> release: package.sh (build + DMG + copy into website/assets)"
    ./package.sh

    echo "==> release: the packaged app must be a release build (no debug-only UI)"
    python3 scripts/check_release_binary.py build-dist/Infinite.app || {
        echo "    !! refusing to upload a debug build"; return 1; }

    echo "==> release: syncing website/assets/Infinite.dmg onto the latest GitHub Release"
    if ! command -v gh >/dev/null 2>&1; then
        echo "    gh CLI not found - skipping Release asset upload; website DMG is still up to date"
        return 0
    fi
    local tag
    tag=$(gh release view --json tagName -q .tagName 2>/dev/null)
    if [ -z "$tag" ]; then
        echo "    no GitHub Release found (or gh not authenticated) - skipping Release asset upload"
        return 0
    fi
    gh release upload "$tag" website/assets/Infinite.dmg --clobber
    echo "    uploaded website/assets/Infinite.dmg onto release $tag"
    # The buyer installer (tools/installer/mac/build_pkg.sh), built by package.sh from the same app.
    gh release upload "$tag" dist/Infinite.pkg --clobber
    echo "    uploaded dist/Infinite.pkg onto release $tag"

    step_release_windows "$tag"
    step_release_linux "$tag"
}

# -------------------------------------------------------------- whatsnew ---
# Standard format: this project now cuts one GitHub Release tag per version
# (v0.2.6, v0.2.7, ...) instead of clobbering assets onto a single perpetual
# "latest" release. Since each version gets its own tag/notes page, there is
# no cross-version accumulation to track and no dates needed in the notes —
# each release's body is just:
#
#   ## What's new in <tag>
#
#   - <one bullet per user-facing change>
#   - ...
#
# This prints CANDIDATE bullets (raw commit subjects since the previous tag,
# with mechanical commits like version bumps and "Release: " DMG rebuilds
# filtered out) to stdout — it does NOT write them to the release. Curate by
# hand before publishing: merge near-duplicate commits (an early fix and its
# later refinement are often one user-facing bullet), drop internal/skill-only
# commits, and verify each claim against the actual diff (see the
# release-notes-audit skill) before `gh release create`/`gh release edit`.
step_whatsnew() {
    local tag="${1:?tag required, e.g. v0.2.7}"
    echo "==> whatsnew: candidate bullets for $tag"

    local prev_tag
    prev_tag=$(git tag --sort=-creatordate --merged HEAD | grep -v "^${tag}\$" | head -1)
    local range="HEAD"
    if [ -n "$prev_tag" ]; then
        range="$prev_tag..HEAD"
        echo "    previous tag: $prev_tag (range: $range)"
    else
        echo "    no previous tag found - listing all of HEAD's history"
    fi

    local entries
    entries=$(git log --no-merges --pretty=format:'%s' "$range" \
        | grep -vi '^Release: ' \
        | grep -vi '^Bump version to ' \
        || true)
    if [ -z "$entries" ]; then
        echo "    no commits found in $range"
        return 1
    fi

    echo
    echo "## What's new in $tag"
    echo
    while IFS= read -r line; do
        echo "- $line"
    done <<< "$entries"
}

# --------------------------------------------------------- release-windows ---
# Windows binaries can't be built on this (macOS) machine, so instead of
# compiling them this pulls the x64/ARM64 .exe already built by the
# `windows` job in .github/workflows/build.yml for the commit just pushed,
# repacks them to match the existing Release asset layout (an `Infinite/`
# folder with the exe + README + LICENSE, zipped), and uploads them onto
# the same GitHub Release the DMG just went to. Best-effort: a missing `gh`,
# a still-running/failed CI run, or a run with no Windows artifacts (e.g.
# both jobs failed) all just print a warning and return - they never fail
# the release step, since the DMG/website deploy already succeeded by the
# time this runs.
step_release_windows() {
    local tag="${1:?tag required}"
    echo "==> release: syncing Windows zips onto release $tag from CI"

    local sha
    sha=$(git rev-parse HEAD)
    local run_id
    run_id=$(ci_run_for_head "$sha")
    if [ -z "$run_id" ] || [ "$run_id" = "null" ]; then
        echo "    no successful CI run found yet for $sha - skipping Windows asset sync"
        echo "    (CI may still be running; re-run 'release' once it's green, or upload manually)"
        return 0
    fi

    local work
    work=$(mktemp -d)
    local arch ok=0
    for arch in x64 ARM64; do
        local art="Infinite-windows-$arch"
        if ! gh run download "$run_id" -n "$art" -D "$work/$art" >/dev/null 2>&1; then
            echo "    $art artifact not found on run $run_id - skipping (job may have failed/continue-on-error)"
            continue
        fi
        local stage="$work/stage-$arch/Infinite"
        mkdir -p "$stage"
        cp -R "$work/$art"/. "$stage/"
        (cd "$work/stage-$arch" && zip -qr "$work/$art.zip" Infinite)
        gh release upload "$tag" "$work/$art.zip" --clobber
        echo "    uploaded $art.zip onto release $tag"
        if gh run download "$run_id" -n "Infinite-Setup-windows-$arch" -D "$work/setup-$arch" >/dev/null 2>&1; then
            gh release upload "$tag" "$work/setup-$arch/Infinite-Setup-windows-$arch.exe" --clobber
            echo "    uploaded Infinite-Setup-windows-$arch.exe onto release $tag"
        fi
        ok=1
    done
    rm -rf "$work"
    if [ "$ok" -eq 0 ]; then
        echo "    no Windows artifacts uploaded - release $tag's Windows zips are unchanged"
    fi
}

# --------------------------------------------------------- release-linux ---
# Mirrors step_release_windows: the AppImage is built by CI's
# `linux-appimage` job (see .github/workflows/build.yml), not on this
# (macOS) machine, so this pulls the artifact for the release commit's CI
# run and uploads it onto the same GitHub Release the DMG/Windows zips just
# went to. Best-effort, same reasoning as release-windows: a missing `gh`,
# a still-running/failed CI run, or a run with no AppImage artifact all
# just print a warning and return - they never fail the release step.
step_release_linux() {
    local tag="${1:?tag required}"
    echo "==> release: syncing Infinite-x86_64.AppImage onto release $tag from CI"

    local sha
    sha=$(git rev-parse HEAD)
    local run_id
    run_id=$(ci_run_for_head "$sha")
    if [ -z "$run_id" ] || [ "$run_id" = "null" ]; then
        echo "    no successful CI run found yet for $sha - skipping Linux asset sync"
        echo "    (CI may still be running; re-run 'release' once it's green, or upload manually)"
        return 0
    fi

    local work
    work=$(mktemp -d)
    if ! gh run download "$run_id" -n "Infinite-x86_64.AppImage" -D "$work" >/dev/null 2>&1; then
        echo "    Infinite-x86_64.AppImage artifact not found on run $run_id - skipping"
        echo "    (linux-appimage job may have failed/continue-on-error)"
        rm -rf "$work"
        return 0
    fi
    gh release upload "$tag" "$work/Infinite-x86_64.AppImage" --clobber
    echo "    uploaded Infinite-x86_64.AppImage onto release $tag"
    if gh run download "$run_id" -n "Infinite-linux-x86_64.tar.gz" -D "$work" >/dev/null 2>&1; then
        gh release upload "$tag" "$work/Infinite-linux-x86_64.tar.gz" --clobber
        echo "    uploaded Infinite-linux-x86_64.tar.gz onto release $tag"
    fi
    rm -rf "$work"
}

# ----------------------------------------------------------------- cleanup ---
# Auto-deletes ONLY files matching unambiguous junk patterns — editor swap
# files, OS cruft, compiled artifacts. That's it.
#
# Byte-identical tracked duplicates are REPORTED, never auto-deleted. An
# earlier version of this script auto-deleted "unreferenced" duplicates
# (no tracked file's text mentions the basename) and, tested against a real
# clone of this repo, it deleted both copies of Infinite_Overview_Deck.pdf
# and The_Node_Field_Guide.pdf (linked from GitHub's own file browser, not
# from any tracked file's text) and every assets/*.iconset/*.png (consumed
# by `iconutil` by directory, never referenced by filename anywhere
# grep-able). "Not grep-referenced" does not mean "unused" — only a human
# knows that. Duplicates are surfaced so you can decide, never removed
# automatically.
step_cleanup() {
    echo "==> cleanup: scanning for junk-pattern files (auto-delete)"
    local junk
    junk=$(git ls-files -z | xargs -0 -I{} sh -c '
        case "{}" in
            *.orig|*.bak|*.swp|*~|*/Thumbs.db|*/__MACOSX/*|*.pyc|*.class) echo "{}" ;;
        esac
    ')
    if [ -n "$junk" ]; then
        echo "    junk-pattern files (deleting):"
        echo "$junk" | sed 's/^/    /'
        echo "$junk" | xargs -I{} git rm -q "{}"
    else
        echo "    no junk-pattern files tracked"
    fi

    echo "==> cleanup: scanning for byte-identical tracked duplicates (report only)"
    local tmp
    tmp=$(mktemp)
    git ls-files | grep -v '^external/' | while read -r f; do
        [ -f "$f" ] || continue
        printf '%s  %s\n' "$(shasum "$f" | cut -d' ' -f1)" "$f"
    done | sort > "$tmp"

    local found=0
    awk '{print $1}' "$tmp" | uniq -d | while read -r hash; do
        echo "    duplicate content:"
        grep "^$hash " "$tmp" | awk '{print $2}' | sed 's/^/      /'
    done
    rm -f "$tmp"
    echo "    (not deleted — review by hand: is each copy actually needed for a"
    echo "     different consumer, like the DMG stage vs. the website download link?)"

    if ! git diff --cached --quiet; then
        echo "    junk-pattern removals above are staged — commit them with the commit subcommand"
    else
        echo "    no junk-pattern files to delete"
    fi
}

# ------------------------------------------------------------------- all ---
case "$STEP" in
    verify) shift; step_verify "$@" ;;
    review) step_review ;;
    commit) shift; step_commit "$@" ;;
    push) step_push ;;
    nodediff) shift; step_nodediff "$@" ;;
    release) step_release ;;
    release-windows) shift; step_release_windows "$@" ;;
    release-linux) shift; step_release_linux "$@" ;;
    verify-assets) shift; step_verify_assets "$@" ;;
    ci-gate) step_ci_gate ;;
    whatsnew) shift; step_whatsnew "$@" ;;
    cleanup) step_cleanup ;;
    all)
        echo "Use individual subcommands (verify/review/commit/push/nodediff/release/cleanup)."
        echo "See SKILL.md — 'all' is intentionally not a single unattended command because"
        echo "commit needs a message and nodediff needs a base ref."
        exit 1
        ;;
    *)
        echo "unknown step: $STEP" >&2
        exit 1
        ;;
esac
