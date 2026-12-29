#!/usr/bin/env bash
# Pre-commit hygiene driver for Infinite.
#
# Builds the app, then drives its built-in env-var-gated self-test harness
# (src/main.cpp, search `getenv("INFINITE_`) through the real compiled
# .app binary — real ImGui frames, real GL draws, real node graph, not a
# mock. Each test spawns a small fixture graph, runs it for N frames, and
# printf's a verdict line ending in "OK"/"PASS"/"SKIP", containing "FAIL", or
# naming a failure ("... - BUG", "SUSPECT", "MISMATCH"). This script greps for
# the failure markers, requires a positive verdict to be present at all, and
# reports pass/fail per check.
#
# Usage:
#   .claude/skills/run-infinite-hygiene/driver.sh --fast              # Tier 1: pre-commit smoke (~8s)
#   .claude/skills/run-infinite-hygiene/driver.sh --auto              # Tier 1 + auto-detected groups from git diff
#   .claude/skills/run-infinite-hygiene/driver.sh --group audio,3d    # Tier 2: specific subsystem groups
#   .claude/skills/run-infinite-hygiene/driver.sh --full              # Tier 3: full suite + screenshot smoke (default)
#   .claude/skills/run-infinite-hygiene/driver.sh --skip-build        # reuse existing build/
#   .claude/skills/run-infinite-hygiene/driver.sh --tests A,B         # only these tests (frames from the catalog)
#   .claude/skills/run-infinite-hygiene/driver.sh --list-tests        # print "<set>\t<NAME:frames>" and exit
#   .claude/skills/run-infinite-hygiene/driver.sh --shot-only         # just render + screenshot, no test suite
#
# Exit code: 0 if the build succeeded and every check passed, 1 otherwise.

set -uo pipefail

# Runs headless and repeatedly; never let UpdateCheck::Start() make a
# network call from here.
export INFINITE_NO_UPDATE_CHECK=1

SKILL_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SKILL_DIR/../../.." && pwd)"
cd "$ROOT"

OS="$(uname -s 2>/dev/null || echo unknown)"
if [ "$OS" = "Darwin" ]; then
  BUILD_DIR="build"
  DEFAULT_BIN="$BUILD_DIR/Infinite.app/Contents/MacOS/Infinite"
  DEFAULT_KNOWN_FAILURES="$(dirname "${BASH_SOURCE[0]}")/known-test-failures.txt"
else
  BUILD_DIR="build-linux"
  DEFAULT_BIN="$BUILD_DIR/Infinite"
  DEFAULT_KNOWN_FAILURES="$(dirname "${BASH_SOURCE[0]}")/known-test-failures-linux.txt"
fi

BIN="${INFINITE_BIN:-$DEFAULT_BIN}"
SKIP_BUILD=0
SHOT_ONLY=0
TIER="full"
EXPLICIT_GROUPS=""
EXPLICIT_TESTS=""
LIST_TESTS=0

while [[ $# -gt 0 ]]; do
  case "$1" in
    --skip-build) SKIP_BUILD=1; shift ;;
    --shot-only) SHOT_ONLY=1; shift ;;
    --fast) TIER="fast"; shift ;;
    --auto) TIER="auto"; shift ;;
    --full) TIER="full"; shift ;;
    --group)
      TIER="group"
      EXPLICIT_GROUPS="$2"
      shift 2
      ;;
    --group=*)
      TIER="group"
      EXPLICIT_GROUPS="${1#*=}"
      shift
      ;;
    --tests) TIER="tests"; EXPLICIT_TESTS="$2"; shift 2 ;;
    --tests=*) TIER="tests"; EXPLICIT_TESTS="${1#*=}"; shift ;;
    --list-tests) LIST_TESTS=1; shift ;;
    *) echo "unknown arg: $1" >&2; exit 2 ;;
  esac
done

# Fixture verdicts are not uniform: the failure branch of a ternary is
# sometimes "FAIL", sometimes "... - BUG", and in 56 places in main.cpp it is
# a bare word like "SUSPECT" or "MISMATCH". Grepping only for FAIL|BUG meant
# every one of those failed silently and the gate stayed green - MACROTEST
# printed MISMATCH for as long as its expectation had been stale and this
# script called it a pass. Match every negative form the harness actually
# emits, and separately require a positive verdict (below), so a fixture that
# dies before printing anything can no longer masquerade as a pass either.
FAIL_MARK='FAIL|BUG$|MISMATCH|SUSPECT|DID NOT MOVE|TONE MISSING'
PASS_MARK=' OK$|OK$|PASS$|SKIP$|SKIP \(.*\)$|CLEAN$|PASS \([0-9]+ flags?\)$'
PASS=0
FAIL=0
FAILED_NAMES=()
source "$ROOT/scripts/audio_param_sweep_check.sh"
KNOWN_FAILURES_FILE="${KNOWN_FAILURES_FILE:-$DEFAULT_KNOWN_FAILURES}"
XFAIL_NAMES=()
STALE_NAMES=()

# Usage: is_known_failure "$name" -> 0 (known) or 1 (not known)
is_known_failure() {
  grep -qE "^${1}\|" "$KNOWN_FAILURES_FILE" 2>/dev/null
}
known_failure_reason() {
  grep -E "^${1}\|" "$KNOWN_FAILURES_FILE" 2>/dev/null | head -1 | cut -d'|' -f2-
}

# ---------------------------------------------------------------------------
# Tier definitions per docs/plans/test-tiering.md
# ---------------------------------------------------------------------------

# Fixtures whose env var is a directory to write media into, not a "1" flag.
DIR_VALUED_TESTS="ARRANGESAMPLETEST ARRANGESAMPLEEXPORTTEST"

TIER1_CHECKS=(
  "UNDOTEST:10"
  "ARRANGETEST:10"
  "TRANSPORTTEST:10"
  "ARRANGEAUDIOTEST:12"
  "ARRANGEVIDEOTEST:12"
  "ARRANGEEDITTEST:10"
  "ARRANGEMARKERTEST:10"
  "SESSIONVIEWTEST:24"
  "ARRANGERENDERTEST:10"
  "ARRANGEWAVETEST:10"
  "CLIPMODBYPASSTEST:10"
  "CLIPFIELDTEST:10"
  "ARRANGESAMPLETEST:400"
  "PATCHTEST:30"
  "ROUNDTRIPTEST:35"
  "LEGACYLOADTEST:8"
  "ROUNDTRIPTEST@de:35"
  "I18NTEST:1"
  "SYPHONPATCHTEST:1"
  "LAUNCHERCARDTEST:1"
  "PATCHLAYOUTTEST:1"
  "PATCHLAYOUTLIVETEST:25"
  "PINDUPTEST:10"
  "BYPASSTEST:30"
  "BYPASSRULETEST:10"
  "BYPASSSWEEPTEST:10"
  "DELETECRASHTEST:8"
  "DSPTEST:1"
  "GENSAMPLETEST:2"
  "AUDIOSUMMARYTEST:1"
  "FIELDTEST:1"
  "FIELDELEMENTTEST:1"
  "FIELDPARAMTEST:1"
  "FIELDSTATETEST:1"
  "FIELDTRANSFERTEST:1"
  "FIELDSAMPLETEST:1"
  "FIELDPIXELTEST:35"
  "SHAPEEDGETEST:35"
  "LAYERSTACKFITTEST:10"
  "FIELDPINSTEST:35"
  "FIELDPINDECLTEST:1"
  "FIELDPINNODETEST:35"
  "PERFMATRIXTEST:1"
  "AUDIOPDCTEST:1"
  "MIDICC14TEST:1"
  "CVRECTEST:1"
  "NOTEPUMPTEST:100000"
  "RECSYNCTEST:1"
  "AUTOSAVEMARKERTEST:1"
  "PATCHWATCHTEST:12"
  "RPCBATCHTEST:12"
  "OSCCONTROLTEST:12"
  "HISTORYTEST:12"
  "PATCHOPENERTEST:1"
  "CLIPBOARDTEST:10"
  "VIEW3DTEST:10"
  "VIEW2DTEST:40"
  "VIEW3DNAVTEST:60"
  "PAGEMENUTEST:6000"
  "VIEW3DEDITTEST:140"
  "EDITMESHREFINETEST:8"
  "FURTEST:8"
  "VIEW3DPIVOTTEST:145"
)

# INFINITE_MIDIPARSETEST is a Linux-only fixture (#if defined(__linux__) in
# main.cpp) exercising the ALSA sequencer event parser with synthetic
# snd_seq_event_t's - it needs no real MIDI hardware or /dev/snd/seq. It is
# appended to TIER1_CHECKS and GROUP_AUDIO conditionally on $OS so macOS and
# Windows runs of this same driver never set an env var their binary doesn't
# recognise (which would print no verdict line and read as a bare FAIL).
if [ "$OS" = "Linux" ]; then
  TIER1_CHECKS+=("MIDIPARSETEST:1" "HOSTENVTEST:1")
fi

GROUP_AUDIO=(
  "AUDIOPARAMSWEEPTEST:1"
  "BLOCKSIZETEST:1"
  "OPFUZZ:90"
  "AUDIOTEARDOWNSWEEPTEST:10"
  "AUDIOGRAPHTEST:8"
  "NEWPATCHAUDIOTEST:16"
  "AUDIOLIFECYCLETEST:8"
  "AUDIORECOVERYTEST:8"
  "AUDIOPDCTEST:1"
  "MIDICC14TEST:1"
  "CVRECTEST:1"
  "NOTEPUMPTEST:100000"
  "RECSYNCTEST:1"
  "RECEXPORTTEST:1"
  "METALLICDECAYTEST:1"
  "FILTERCURVECACHETEST:110"
  "TEXTMOVETEST:10"
  "ALIASTEST:1"
  "OVERSAMPLETEST:1"
  "SYNTHSIMDTEST:1"
  "SATURATORTEST:1"
  "FMTEST:1"
  "PARTIALSTEST:1"
  "STRINGTEST:1"
  "PHYSMODELTEST:1"
  "SHOWSETTEST:3000"
  "SHOWSAFETYTEST:3000"
  "QUITSTALLTEST:3000"
  "SPLITTERTEST:1"
  "PITCHTEST:1"
  "FXAUDIT:1"
  "SYNTHAUDIT:1"
  "FACTORYPRESETTEST:1"
  "PICTUREPRESETTEST:2000"
  "CONVOLUTIONTEST:1"
  "MOLDERTEST:1"
  "NOTEAUDIT:1"
  "IOAUDIT:1"
  "GEOAUDIT:1"
  "COMPAUDIT:1"
)
if [ "$OS" = "Linux" ]; then
  GROUP_AUDIO+=("MIDIPARSETEST:1")
fi

GROUP_3D=(
  "GEOTEST:30"
  "MESHOPTEST:30"
  "TEXT3DTEST:30"
  "PATHOCEANTEST:35"
  "SHADOWTEST:35"
  "MATFRAMETEST:35"
  "MAPTEST:35"
  "PADPATHTEST:35"
  "3DTEST:35"
  "TRANSFORMSWEEPTEST:10"
  "MAPPINGSWEEPTEST:10"
  "MATERIALSWEEPTEST:10"
  "TEXTURESWEEPTEST:10"
  "POINTCLOUDSWEEPTEST:10"
  "GPUPOINTSTEST:15"
  "COLOURSWEEPTEST:10"
  "LIVEISSUETEST:12"
  "INSTANCESWEEPTEST:10"
  "CHAINFUZZTEST:15"
  "REVISIONSWEEPTEST:10"
  "ENVTEST:14"
  "WRAPTEST:35"
  "GROUP3DTEST:10"
)

GROUP_UI=(
  "CANVASLINKTEST:110"
  "LINKDROPTEST:8"
  "ARRANGEEDITTEST:10"
  "ARRANGEMARKERTEST:10"
  "ARRANGERENDERTEST:10"
  "ARRANGEWAVETEST:10"
  "CLIPMODBYPASSTEST:10"
  "CLIPFIELDTEST:10"
  "GROUPTEST:30"
  "COMMENTTEST:15"
  "HIDETEST:35"
  "SELECTTEST:35"
  "DISTRIBUTETEST:10"
  "INSTANCESELECTTEST:10"
  "MINIVIEWPORTTEST:12"
  "COLORTEST:13"
  "DROPPERTEST:26"
  "PALETTETEST:30"
  "DRAGTEST:35"
  "KBCURSORTEST:260"
  "NAVTEST:30"
  "ARRANGEKEYSTEST:10"
  "NEWSYNTHTEST:40"
  "DROPSOUNDTEST:14"
  "PANELDROPTEST:14"
  "FINDTEST:190"
  "UXLEFTOVERSTEST:25"
  "TEXTFOCUSTEST:12"
  "THEMECONTRASTTEST:10"
  "KBDISCRETETEST:420"
  "WTDRAGTEST:80"
  "NODETITLETEST:10"
  "UISCALETEST:40"
  "UITYPETEST:10"
  "UILAYOUTTEST:10"
  "UIINTERACTTEST:10"
  "UICOMPTEST:10"
)

GROUP_MODULATION=(
  "MODAUDIT:1"
  "MACROTEST:30"
  "MODBOUNDSTEST:30"
  "MSEGTEST:1"
  "CURVEM1TEST:40"
  "CURVEMOTIONTEST:70"
  "VOICEMODTEST:1"
  "VOICEMODFRAMETEST:30"
  "MPCMODTEST:30"
  "LOOPERTRIGTEST:30"
  "MIDILEARNTEST:34"
  "MODMATRIXTEST:25"
  "GESTUREUNDOTEST:12"
  "OFFLINECLOCKTEST:8"
  "CULLDRIVENTEST:30"
  "PERFMATRIXTEST:1"
  "PERFBOUNDSTEST:40"
  "MOVELOGTEST:30"
  "MOVESTATSTEST:30"
  "PREDBINDTEST:120"
  "DRIFTTEST:40"
  "MODDROPDOWNUNDOTEST:66"
  "RENDER3DFOLDTEST:50"
  "KEYEDSTARTEST:26"
)

GROUP_VIDEO=(
  "ARRANGEVIDEOTEST:12"
  "VIDEOAUDIOTEST:70"
  "VIDEOSPEEDTEST:186"
  "RECEXPORTTEST:1"
  "RECSYNCTEST:1"
  "VIDEOEXACTTEST:1"
)

GROUP_MEDIA=(
  "SAMPLERDRAGTEST:600"
  "MEDIADRAGTEST:600"
  "PLUGINDRAGTEST:600"
  "PLUGINSCANTEST:1"
  "PLUGINNODETEST:1"
  "PLUGINCRASHTEST:1"
  "MIDIBENDTEST:1"
  "VST3SCANTEST:1"
  "BROWSERSORTTEST:1"
  "DIAGZIPTEST:1" "SAVEMEDIATEST:1" "FORMULASTTEST:1"
  "LIBREFRESHTEST:1"
)
if [ "$OS" = "Linux" ]; then
  GROUP_MEDIA+=("VST3EDITORSHOTTEST:1" "VST3BLOCKLISTTEST:1")
fi

GROUP_COMPOSITING=(
  "PHASEATEST:35"
  "PHASECTEST:35"
  "PHASEDTEST:35"
  "PHASEETEST:35"
  "PHASEFTEST:35"
  "PHASE1TEST:35"
  "PHASE4TEST:10"
  "BUGTEST:35"
  "FIXTEST:35"
  "LIVETEST:35"
  "REMOVEBGTEST:1"
  "CURVESLUTTEST:10"
  "IMGAUDIT:1"
  "PREDCOLORTEST:1"
  "PREDQUANTIZETEST:1"
  "PREDVELOCITYTEST:1"
  "PREDRHYTHMTEST:1"
)

FULL_TESTS=(
  "ALIASTEST:1"
  "OVERSAMPLETEST:1"
  "SYNTHSIMDTEST:1"
  "SATURATORTEST:1"
  "FMTEST:1"
  "PARTIALSTEST:1"
  "STRINGTEST:1"
  "PHYSMODELTEST:1"
  "SHOWSETTEST:3000"
  "SHOWSAFETYTEST:3000"
  "QUITSTALLTEST:3000"
  "SPLITTERTEST:1"
  "PITCHTEST:1"
  "FXAUDIT:1"
  "MODAUDIT:1"
  "SYNTHAUDIT:1"
  "FACTORYPRESETTEST:1"
  "PICTUREPRESETTEST:2000"
  "CONVOLUTIONTEST:1"
  "MOLDERTEST:1"
  "NOTEAUDIT:1"
  "IOAUDIT:1"
  "GEOAUDIT:1"
  "COMPAUDIT:1"
  "LINKDROPTEST:8"
  "NODETITLETEST:10"
  "FILTERCURVECACHETEST:110"
  "TEXTMOVETEST:10"
  "FIELDTEST:1"
  "FIELDELEMENTTEST:1"
  "FIELDPARAMTEST:1"
  "FIELDSTATETEST:1"
  "FIELDTRANSFERTEST:1"
  "FIELDSAMPLETEST:1"
  "UNDOTEST:10"
  "ARRANGETEST:10"
  "TRANSPORTTEST:10"
  "ARRANGEAUDIOTEST:12"
  "ARRANGEVIDEOTEST:12"
  "ARRANGEEDITTEST:10"
  "ARRANGEMARKERTEST:10"
  "ARRANGERENDERTEST:10"
  "ARRANGEWAVETEST:10"
  "CLIPMODBYPASSTEST:10"
  "CLIPFIELDTEST:10"
  "ARRANGESAMPLETEST:400"
  "ARRANGESAMPLEEXPORTTEST:900"
  "UNDOPERFTEST:10"
  "PATCHTEST:30"
  "ROUNDTRIPTEST:35"
  "ROUNDTRIPTEST@de:35"
  "I18NTEST:1"
  "SYPHONPATCHTEST:1"
  "LAUNCHERCARDTEST:1"
  "PATCHLAYOUTTEST:1"
  "PATCHLAYOUTLIVETEST:25"
  "KEYEDSTARTEST:26"
  "GROUPTEST:30"
  "COMMENTTEST:15"
  "HIDETEST:35"
  "SELECTTEST:35"
  "DISTRIBUTETEST:10"
  "PHASE4TEST:10"
  "INSTANCESELECTTEST:10"
  "MINIVIEWPORTTEST:12"
  "COLORTEST:13"
  "DROPPERTEST:26"
  "MACROTEST:30"
  "MODBOUNDSTEST:30"
  "MSEGTEST:1"
  "CURVEM1TEST:40"
  "CURVEMOTIONTEST:70"
  "VOICEMODTEST:1"
  "VOICEMODFRAMETEST:30"
  "MPCMODTEST:30"
  "LOOPERTRIGTEST:30"
  "MIDILEARNTEST:34"
  "MODMATRIXTEST:25"
  "GESTUREUNDOTEST:12"
  "OFFLINECLOCKTEST:8"
  "CULLDRIVENTEST:30"
  "MODDROPDOWNUNDOTEST:66"
  "RENDER3DFOLDTEST:50"
  "PALETTETEST:30"
  "BYPASSTEST:30"
  "BYPASSRULETEST:10"
  "BYPASSSWEEPTEST:10"
  "GEOTEST:30"
  "MESHOPTEST:30"
  "TEXT3DTEST:30"
  "PATHOCEANTEST:35"
  "SHADOWTEST:35"
  "MATFRAMETEST:35"
  "MAPTEST:35"
  "PADPATHTEST:35"
  "BUGTEST:35"
  "FIXTEST:35"
  "3DTEST:35"
  "TRANSFORMSWEEPTEST:10"
  "MAPPINGSWEEPTEST:10"
  "REVISIONSWEEPTEST:10"
  "ENVTEST:14"
  "PHASEATEST:35"
  "PHASECTEST:35"
  "PHASEDTEST:35"
  "PHASEETEST:35"
  "PHASEFTEST:35"
  "WRAPTEST:35"
  "GROUP3DTEST:10"
  "LIVETEST:35"
  "PHASE1TEST:35"
  "DELETECRASHTEST:8"
  "AUDIOGRAPHTEST:8"
  "NEWPATCHAUDIOTEST:16"
  "AUTOSAVETEST:8"
  "VIDEOAUDIOTEST:70"
  "VIDEOSPEEDTEST:186"
  "DRAGTEST:35"
  "KBCURSORTEST:260"
  "NAVTEST:30"
  "ARRANGEKEYSTEST:10"
  "NEWSYNTHTEST:40"
  "DROPSOUNDTEST:14"
  "PANELDROPTEST:14"
  "FINDTEST:190"
  "THEMECONTRASTTEST:10"
  "KBDISCRETETEST:420"
  "WTDRAGTEST:80"
  "PINDUPTEST:10"
  "UISCALETEST:40"
  "PERFMATRIXTEST:1"
  "PERFBOUNDSTEST:40"
  "AUDIOPARAMSWEEPTEST:1"
  "AUDIOTEARDOWNSWEEPTEST:10"
  "AUDIOPDCTEST:1"
  "RECSYNCTEST:1"
  "VIDEOEXACTTEST:1"
  "RECEXPORTTEST:1"
  "AUDIOLIFECYCLETEST:8"
  "AUDIORECOVERYTEST:8"
  "SAMPLERDRAGTEST:600"
  "MEDIADRAGTEST:600"
  "PLUGINDRAGTEST:600"
  "PLUGINSCANTEST:1"
  "PLUGINNODETEST:1"
  "PLUGINCRASHTEST:1"
  "MIDIBENDTEST:1"
  "VST3SCANTEST:1"
  "AUTOSAVEMARKERTEST:1"
  "PATCHWATCHTEST:12"
  "RPCBATCHTEST:12"
  "OSCCONTROLTEST:12"
  "HISTORYTEST:12"
  "PATCHOPENERTEST:1"
  "CLIPBOARDTEST:10"
  "VIEW3DTEST:10"
  "VIEW2DTEST:40"
  "VIEW3DNAVTEST:60"
  "PAGEMENUTEST:6000"
  "VIEW3DEDITTEST:140"
  "EDITMESHREFINETEST:8"
  "FURTEST:8"
  "VIEW3DPIVOTTEST:145"
  "REMOVEBGTEST:1"
  "CURVESLUTTEST:10"
  "IMGAUDIT:1"
  "METALLICDECAYTEST:1"
  "PREDCOLORTEST:1"
  "PREDQUANTIZETEST:1"
  "PREDVELOCITYTEST:1"
  "PREDRHYTHMTEST:1"
)
if [ "$OS" = "Linux" ]; then
  FULL_TESTS+=("MIDIPARSETEST:1" "VST3EDITORSHOTTEST:1" "VST3BLOCKLISTTEST:1")
fi

# Helper to add checks uniquely to an array
declare -a SELECTED_TESTS=()
add_checks() {
  for item in "$@"; do
    local exists=0
    for existing in "${SELECTED_TESTS[@]:-}"; do
      if [[ "$existing" == "$item" ]]; then
        exists=1; break
      fi
    done
    if [[ $exists -eq 0 ]]; then
      SELECTED_TESTS+=("$item")
    fi
  done
}

add_group() {
  local grp="$1"
  case "$grp" in
    audio) add_checks "${GROUP_AUDIO[@]}" ;;
    3d|geometry) add_checks "${GROUP_3D[@]}" ;;
    ui|editor) add_checks "${GROUP_UI[@]}" ;;
    modulation) add_checks "${GROUP_MODULATION[@]}" ;;
    video|export) add_checks "${GROUP_VIDEO[@]}" ;;
    media|browser) add_checks "${GROUP_MEDIA[@]}" ;;
    compositing|misc) add_checks "${GROUP_COMPOSITING[@]}" ;;
    *) echo "Warning: unknown group '$grp' ignored" >&2 ;;
  esac
}

RUN_SHOT=0

# The catalog for tools/hunt: every set and its specs, one per line.
if [[ $LIST_TESTS -eq 1 ]]; then
  for t in "${TIER1_CHECKS[@]}"; do printf 'tier1\t%s\n' "$t"; done
  for t in "${GROUP_AUDIO[@]}"; do printf 'audio\t%s\n' "$t"; done
  for t in "${GROUP_3D[@]}"; do printf '3d\t%s\n' "$t"; done
  for t in "${GROUP_UI[@]}"; do printf 'ui\t%s\n' "$t"; done
  for t in "${GROUP_MODULATION[@]}"; do printf 'modulation\t%s\n' "$t"; done
  for t in "${GROUP_VIDEO[@]}"; do printf 'video\t%s\n' "$t"; done
  for t in "${GROUP_MEDIA[@]}"; do printf 'media\t%s\n' "$t"; done
  for t in "${GROUP_COMPOSITING[@]}"; do printf 'compositing\t%s\n' "$t"; done
  for t in "${FULL_TESTS[@]}"; do printf 'full\t%s\n' "$t"; done
  exit 0
fi

# --tests NAME[,NAME]: a bare NAME takes its frame count from the catalog; NAME:frames is used as given.
if [[ "$TIER" == "tests" ]]; then
  CATALOG=("${TIER1_CHECKS[@]}" "${FULL_TESTS[@]}" "${GROUP_AUDIO[@]}" "${GROUP_3D[@]}" "${GROUP_UI[@]}" \
           "${GROUP_MODULATION[@]}" "${GROUP_VIDEO[@]}" "${GROUP_MEDIA[@]}" "${GROUP_COMPOSITING[@]}")
  IFS=',' read -ra WANT <<< "$EXPLICIT_TESTS"
  for w in "${WANT[@]}"; do
    [[ -z "$w" ]] && continue
    if [[ "$w" == *:* ]]; then add_checks "$w"; continue; fi
    found=""
    for c in "${CATALOG[@]}"; do
      if [[ "${c%%:*}" == "$w" ]]; then found="$c"; break; fi
    done
    if [[ -z "$found" ]]; then echo "unknown test '$w' (not in the catalog; pass NAME:frames)" >&2; exit 2; fi
    add_checks "$found"
  done
  echo "Tier tests: ${#SELECTED_TESTS[@]} named checks"
fi

if [[ "$TIER" == "fast" ]]; then
  echo "Tier 1: Pre-commit smoke (${#TIER1_CHECKS[@]} checks)"
  add_checks "${TIER1_CHECKS[@]}"
elif [[ "$TIER" == "group" ]]; then
  echo "Tier 2: Explicit groups [$EXPLICIT_GROUPS]"
  IFS=',' read -ra GRP_ARRAY <<< "$EXPLICIT_GROUPS"
  for g in "${GRP_ARRAY[@]}"; do
    add_group "$g"
  done
elif [[ "$TIER" == "auto" ]]; then
  DIFF_FILES=$(git diff --name-only HEAD 2>/dev/null || true)
  STAGED_FILES=$(git diff --cached --name-only 2>/dev/null || true)
  UNTRACKED_FILES=$(git status --porcelain 2>/dev/null | awk '{print $2}' || true)
  ALL_DIFF=$(printf "%s\n%s\n%s" "$DIFF_FILES" "$STAGED_FILES" "$UNTRACKED_FILES" | sort -u | grep -v '^$' || true)

  if echo "$ALL_DIFF" | grep -qE 'src/core/Patch\.cpp|NodeFactory|INode\.h'; then
    echo "Tier auto: Cross-cutting change detected in diff -> escalating to Tier 3 (Full suite)"
    TIER="full"
    SELECTED_TESTS=("${FULL_TESTS[@]}")
    RUN_SHOT=1
  elif [[ -z "$ALL_DIFF" ]]; then
    echo "Tier auto: No local diff detected -> running Tier 1 smoke"
    add_checks "${TIER1_CHECKS[@]}"
  else
    add_checks "${TIER1_CHECKS[@]}"
    SELECTED_GROUPS=()
    if echo "$ALL_DIFF" | grep -qE 'src/audio/|src/nodes/Audio|Sequencer|Resonator'; then
      SELECTED_GROUPS+=("audio"); add_group "audio"
    fi
    if echo "$ALL_DIFF" | grep -qE 'src/nodes/Geometry|Mesh|src/core/Mesh\.|3D|Ocean|Path'; then
      SELECTED_GROUPS+=("3d"); add_group "3d"
    fi
    if echo "$ALL_DIFF" | grep -qE 'src/main\.cpp|src/core/NodeViewport\.|imgui'; then
      SELECTED_GROUPS+=("ui"); add_group "ui"
    fi
    if echo "$ALL_DIFF" | grep -qE 'src/core/Modulation\.|Macro|PerfMatrix'; then
      SELECTED_GROUPS+=("modulation"); add_group "modulation"
    fi
    if echo "$ALL_DIFF" | grep -qE 'OutputNode|Recorder|Muxer|Decoder|Platform.*Video'; then
      SELECTED_GROUPS+=("video"); add_group "video"
    fi
    if echo "$ALL_DIFF" | grep -qE 'Scanner|Browser|SampleFolders|MediaFolders'; then
      SELECTED_GROUPS+=("media"); add_group "media"
    fi
    if echo "$ALL_DIFF" | grep -qE 'src/nodes/Blend|Curves|Feedback|Filter'; then
      SELECTED_GROUPS+=("compositing"); add_group "compositing"
    fi

    if [[ ${#SELECTED_GROUPS[@]} -gt 0 ]]; then
      echo "Tier auto: Selected Tier 1 + groups [${SELECTED_GROUPS[*]}] (${#SELECTED_TESTS[@]} checks total)"
    else
      echo "Tier auto: No specific subsystem diff detected -> running Tier 1 smoke (${#SELECTED_TESTS[@]} checks)"
    fi
  fi
fi

if [[ "$TIER" == "full" ]]; then
  echo "Tier 3: Full gate (${#FULL_TESTS[@]} checks + screenshot smoke)"
  SELECTED_TESTS=("${FULL_TESTS[@]}")
  RUN_SHOT=1
fi

step() { printf '\n== %s ==\n' "$1"; }

# ---------------------------------------------------------------------------
step "Build"
if [ "$SKIP_BUILD" -eq 1 ]; then
  echo "skipped (--skip-build)"
elif [ "$OS" = "Linux" ]; then
  echo "building with tools/linux/build.sh"
  if ! ./tools/linux/build.sh 2>&1 | tee /tmp/infinite_build.log; then
    echo "BUILD FAILED — see /tmp/infinite_build.log"
    exit 1
  fi
elif [ -f "$BUILD_DIR/CMakeCache.txt" ]; then
  if ! python3 scripts/ibuild.py run -- cmake --build "$BUILD_DIR" -j"$(python3 scripts/ibuild.py jobs 2>/dev/null || echo 2)" 2>&1 | tee /tmp/infinite_build.log; then
    echo "BUILD FAILED — see /tmp/infinite_build.log"
    exit 1
  fi
else
  echo "no existing build/, configuring fresh"
  if ! cmake -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Debug 2>&1 | tee /tmp/infinite_build.log; then
    echo "CONFIGURE FAILED — see /tmp/infinite_build.log"
    exit 1
  fi
  if ! python3 scripts/ibuild.py run -- cmake --build "$BUILD_DIR" -j"$(python3 scripts/ibuild.py jobs 2>/dev/null || echo 2)" 2>&1 | tee -a /tmp/infinite_build.log; then
    echo "BUILD FAILED — see /tmp/infinite_build.log"
    exit 1
  fi
fi

if [ ! -x "$BIN" ]; then
  echo "binary not found at $BIN after build"
  exit 1
fi

# ---------------------------------------------------------------------------
if [ "$RUN_SHOT" -eq 1 ] || [ "$SHOT_ONLY" -eq 1 ]; then
  step "Visual smoke (screenshot)"
  SHOT="/tmp/infinite_hygiene_shot.png"
  rm -f "$SHOT"
  IMAGERESYNTH_SCREENSHOT="$SHOT" INFINITE_SHOWCASE=1 "$BIN" >/tmp/infinite_shot.log 2>&1
  if [ -f "$SHOT" ]; then
    echo "wrote $SHOT — Read it to eyeball rendering (nodes, previews, chrome all draw correctly)"
  else
    echo "SCREENSHOT FAILED — see /tmp/infinite_shot.log"
    FAIL=$((FAIL+1))
    FAILED_NAMES+=("SCREENSHOT")
  fi

  if [ "$SHOT_ONLY" -eq 1 ]; then
    echo
    echo "shot-only run — skipping test suite"
    exit 0
  fi
fi

# ---------------------------------------------------------------------------
step "Self-test suite (${#SELECTED_TESTS[@]} checks)"
for spec in "${SELECTED_TESTS[@]}"; do
  name="${spec%%:*}"
  frames="${spec##*:}"
  out="/tmp/infinite_test_${name}.log"
  # Most fixtures are switched on with a plain "=1". A few take a WRITABLE
  # DIRECTORY instead, because they render real media (WAV/MP4) and then
  # re-read it to measure the result; give each one a fresh temp dir per run
  # so a stale file from the last run can never be what gets measured.
  case " $DIR_VALUED_TESTS " in
    *" $name "*) test_value="$(mktemp -d "/tmp/infinite_${name}.XXXXXX")" ;;
    *)           test_value=1 ;;
  esac
  # "NAME@de" runs NAME under interface language de (locale-leak check, docs/plans/i18n D6).
  base="${name%%@*}"; lang=""; [ "$base" != "$name" ] && lang="${name#*@}"
  t0=$(date +%s.%N 2>/dev/null || date +%s)
  env "INFINITE_${base}=$test_value" INFINITE_LANG="$lang" INFINITE_EXITAFTER="$frames" "$BIN" >"$out" 2>&1
  rc=$?
  # HUNT_TIMES=FILE: one "NAME<TAB>seconds<TAB>rc" line per test, so tools/hunt can fit tiers to a time budget.
  if [ -n "${HUNT_TIMES:-}" ]; then
    printf '%s\t%s\t%s\n' "$name" "$(echo "$(date +%s.%N 2>/dev/null || date +%s) - $t0" | bc 2>/dev/null || echo 0)" "$rc" >>"$HUNT_TIMES"
  fi
  if [ $rc -ne 0 ]; then
    if is_known_failure "$name"; then
      echo "  [xfail] $name — exited $rc, baselined: $(known_failure_reason "$name")"
      XFAIL_NAMES+=("$name")
    else
      echo "  [CRASH] $name — exited $rc, see $out"
      # The log stays on the runner (an artifact at best), so show its end here: that is where a test prints its FAIL line.
      { grep -E 'FAIL|ERROR|Assertion|terminate' "$out" | head -n 20; echo '...'; tail -n 15 "$out"; } \
        | grep -v -e 'xkbcomp' -e '^> Warning:' | sed 's/^/      | /'
      FAIL=$((FAIL+1)); FAILED_NAMES+=("$name (crash)")
    fi
    continue
  fi
  if [ "$name" = "AUDIOPARAMSWEEPTEST" ]; then
    # Per-param verdict, not the summary line; see scripts/audio_param_sweep_check.sh.
    audio_param_sweep_grade "$out"
    xfail=$APS_XFAIL; newfail=$APS_NEWFAIL; nowpass=$APS_NOWPASS
    cat "$APS_XFAIL_LOG"
    if [ $newfail -gt 0 ] || [ $nowpass -gt 0 ]; then
      echo "  [FAIL]  $name — $xfail xfail, $newfail new failure(s), $nowpass now-passing baselined param(s) — see $out"
      for l in "${APS_DETAIL[@]}"; do echo "          $l"; done
      FAIL=$((FAIL+1)); FAILED_NAMES+=("$name")
    else
      echo "  [pass]  $name  — $xfail xfail (baselined blind spots, see $APS_XFAIL_LOG), 0 new"
      PASS=$((PASS+1))
    fi
    continue
  fi

  if [ "$name" = "ARRANGESAMPLEEXPORTTEST" ]; then
    # This fixture deliberately prints no verdict: it only renders
    # export_audio.wav and export_av.mp4 through the real render queue, and
    # measuring them is an out-of-app job so the check cannot accidentally
    # share the app's own arithmetic (see the comment at its frameId == 4
    # branch in src/main.cpp). Both files are a 6 s window in which a 100 BPM
    # click synced at 120 starts at beat 2, so the first click and the first
    # non-black frame both belong at exactly 1.0 s, with clicks on a 0.5 s
    # grid after it.
    if ! grep -q "arrange sample export finished" "$out"; then
      echo "  [FAIL]  $name — render queue never drained, see $out"
      FAIL=$((FAIL+1)); FAILED_NAMES+=("$name (queue never drained)")
      continue
    fi
    if grep -q "NOT DONE" "$out"; then
      echo "  [FAIL]  $name — a render job did not reach Done, see $out"
      grep "export job" "$out" | sed 's/^/          /'
      FAIL=$((FAIL+1)); FAILED_NAMES+=("$name (job not done)")
      continue
    fi
    export_verdict=$(python3 "$SKILL_DIR/check-arrange-export.py" "$test_value" 2>&1)
    export_rc=$?
    if [ $export_rc -ne 0 ]; then
      echo "  [FAIL]  $name — exported files do not measure up, see $out"
      echo "$export_verdict" | sed 's/^/          /'
      FAIL=$((FAIL+1)); FAILED_NAMES+=("$name")
    else
      echo "  [pass]  $name  — $export_verdict"
      PASS=$((PASS+1))
    fi
    continue
  fi

  if grep -qE "$FAIL_MARK" "$out"; then
    if is_known_failure "$name"; then
      echo "  [xfail] $name — baselined: $(known_failure_reason "$name") — see $out"
      XFAIL_NAMES+=("$name")
    else
      echo "  [FAIL]  $name — see $out"
      grep -E "$FAIL_MARK" "$out" | sed 's/^/          /'
      # The log stays on the runner, so show the lines the fixture printed before its verdict.
      grep -vE "$FAIL_MARK|xkbcomp|^> |Could not resolve|ALSA lib|Jack|jack server|Cannot connect" "$out" | tail -n 25 | sed 's/^/          | /'
      FAIL=$((FAIL+1)); FAILED_NAMES+=("$name")
    fi
  elif ! grep -qE "$PASS_MARK" "$out"; then
    # No failure marker AND no verdict at all: the fixture never reached its
    # assertion. Silence is not a pass.
    if is_known_failure "$name"; then
      echo "  [xfail] $name — no verdict printed, baselined: $(known_failure_reason "$name") — see $out"
      XFAIL_NAMES+=("$name")
    else
      echo "  [FAIL]  $name — no verdict printed, see $out"
      FAIL=$((FAIL+1)); FAILED_NAMES+=("$name (no verdict)")
    fi
  else
    verdict=$(grep -E "$PASS_MARK" "$out" | tail -1)
    # Quality gate (docs/quality/README.md): QUALITY rows a check prints are held
    # to the targets in docs/quality/registry.tsv; a release-gated miss fails it.
    if grep -q '^QUALITY ' "$out"; then
      qout=$(python3 "$ROOT/tools/quality/quality.py" check --source "$base" "$out" 2>&1); qrc=$?
      if [ $qrc -ne 0 ]; then
        echo "  [FAIL]  $name — quality gate, see $out"
        echo "$qout" | grep -E "CHECK FAIL|quality:" | sed 's/^/          /'
        FAIL=$((FAIL+1)); FAILED_NAMES+=("$name (quality gate)")
        continue
      fi
      verdict="$verdict; $(echo "$qout" | tail -1)"
    fi
    if is_known_failure "$name"; then
      echo "  [stale-baseline] $name — now passes, delete its line from known-test-failures.txt"
      STALE_NAMES+=("$name")
      PASS=$((PASS+1))
    else
      echo "  [pass]  $name  ${verdict:+— $verdict}"
      PASS=$((PASS+1))
    fi
  fi
done

# ---------------------------------------------------------------------------
# Design lints + component-gallery goldens run whenever the ui group did (tools/design/).
if [[ " ${SELECTED_TESTS[*]:-} " == *" FINDTEST:190 "* ]]; then
  step "Design lints and gallery goldens"
  for lint in "contrast.py" "motion_lint.py" "ratchet.py" "golden.py"; do
    if lint_out=$(python3 "$ROOT/tools/design/$lint" 2>&1); then
      echo "  [pass]  design/$lint  — $(echo "$lint_out" | tail -1)"; PASS=$((PASS+1))
    else
      echo "  [FAIL]  design/$lint"; echo "$lint_out" | tail -8 | sed 's/^/          /'
      FAIL=$((FAIL+1)); FAILED_NAMES+=("design/$lint")
    fi
  done
fi

# ---------------------------------------------------------------------------
step "Summary"
echo "passed: $PASS   failed: $FAIL   xfail (known, see known-test-failures.txt): ${#XFAIL_NAMES[@]}"
if [ ${#XFAIL_NAMES[@]} -gt 0 ]; then
  echo "xfail checks: ${XFAIL_NAMES[*]}"
fi
if [ ${#STALE_NAMES[@]} -gt 0 ]; then
  echo "stale baseline entries (now passing, delete these lines from known-test-failures.txt): ${STALE_NAMES[*]}"
fi
if [ $FAIL -gt 0 ]; then
  echo "failing checks: ${FAILED_NAMES[*]}"
  echo
  echo "Only these are real: xfail lines above are already accounted for in"
  echo "known-test-failures.txt — do not re-run them to confirm, that file IS"
  echo "the confirmation. If a failing check above isn't pre-existing, fix it;"
  echo "if it IS pre-existing and unrelated to your change, add a line to"
  echo "known-test-failures.txt (after confirming against source) instead of"
  echo "re-deriving that fact on every run."
  exit 1
fi
if [ ${#STALE_NAMES[@]} -gt 0 ]; then
  echo "all real checks green, but stale baseline entries above need cleanup."
fi
echo "all checks green."
exit 0
