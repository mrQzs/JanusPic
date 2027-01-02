#!/bin/bash
# Two-phase Developer ID signing / notarization, run in a LOCAL Terminal.app on
# the signing Mac (SSH cannot unlock the login keychain private-key ACL:
# codesign fails there with errSecInternalComponent).
#
#   bash scripts/sign-notarize-macos.sh verify    [build-dir]   (default)
#       Unlock keychain -> Developer ID sign + package -> black-box UI acceptance.
#       NO notarization submission. Verify the whole flow first.
#
#   bash scripts/sign-notarize-macos.sh notarize
#       Submit the ALREADY-BUILT dist artifacts to Apple, staple tickets,
#       stapler validate + spctl proof, then re-run acceptance with
#       --expect-notarized. statusCode 7000 (team not yet configured) keeps the
#       signed artifacts and exits 0; re-run once Apple enables the team.
#
#   bash scripts/sign-notarize-macos.sh all       [build-dir]
#       verify + notarize in one go.
set -euo pipefail
cd "$(dirname "$0")/.."

MODE="${1:-verify}"
BUILD_DIR="${2:-build/macos-x64-release}"
IDENTITY="${APPLE_DEVELOPER_ID_APP:-Developer ID Application: Felix Raymon Voss (BD39TQXG8W)}"
KEYCHAIN="$HOME/Library/Keychains/login.keychain-db"

if [[ "$(uname -s)" != "Darwin" ]]; then
  echo "Error: run this on the signing Mac." >&2; exit 1
fi
if [[ -n "${SSH_CONNECTION:-}" ]]; then
  echo "Error: SSH sessions cannot unlock the keychain ACL (errSecInternalComponent)." >&2
  echo "Open Terminal.app on the Mac itself and re-run this script." >&2
  exit 1
fi
case "$MODE" in verify|notarize|all) ;; *) echo "Usage: $0 [verify|notarize|all] [build-dir]" >&2; exit 2 ;; esac

ARCH="$(uname -m)"; [[ "$ARCH" == "arm64" ]] && ARCH=arm64 || ARCH=x64
VERSION="$(python3 -B -c 'import pathlib,re;print(re.search(r"VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)",pathlib.Path("CMakeLists.txt").read_text()).group(1))')"
DMG="dist/JanusPic-${VERSION}-darwin-${ARCH}.dmg"
ZIP="dist/JanusPic-${VERSION}-darwin-${ARCH}.app.zip"

unlock_keychain() {
  echo "==> Unlocking login keychain (password prompt)..."
  security unlock-keychain "$KEYCHAIN"
  echo "==> Authorizing codesign partition list (password prompt again)..."
  security set-key-partition-list -S apple-tool:,apple:,codesign: -s -k "" "$KEYCHAIN" >/dev/null
}

load_notary_creds() {
  [[ -f "$HOME/.januspic-notary/env.sh" ]] && source "$HOME/.januspic-notary/env.sh"
  NOTARY_ARGS=()
  if [[ -n "${APPLE_NOTARY_PROFILE:-}" ]]; then
    NOTARY_ARGS=(--keychain-profile "$APPLE_NOTARY_PROFILE")
  elif [[ -n "${APPLE_API_KEY:-}" && -n "${APPLE_API_KEY_ID:-}" && -n "${APPLE_API_ISSUER:-}" ]]; then
    NOTARY_ARGS=(--key "$APPLE_API_KEY" --key-id "$APPLE_API_KEY_ID" --issuer "$APPLE_API_ISSUER")
  elif [[ -n "${APPLE_ID:-}" && -n "${APPLE_APP_SPECIFIC_PASSWORD:-}" && -n "${APPLE_TEAM_ID:-}" ]]; then
    NOTARY_ARGS=(--apple-id "$APPLE_ID" --password "$APPLE_APP_SPECIFIC_PASSWORD" --team-id "$APPLE_TEAM_ID")
  else
    echo "Error: no notarization credentials (env.sh / APPLE_NOTARY_PROFILE / APPLE_ID trio)." >&2
    exit 1
  fi
}

# submit <file> -> sets SUBMIT_ID / SUBMIT_STATUS / SUBMIT_CODE
submit_notarization() {
  local target="$1" json rc=0
  json="$(mktemp /tmp/janus-notary.XXXXXX.json)"
  xcrun notarytool submit "$target" "${NOTARY_ARGS[@]}" --wait --output-format json > "$json" 2>&1 || rc=$?
  local parsed
  parsed="$(python3 -B - "$json" <<'PYEOF'
import json, sys
raw = open(sys.argv[1], encoding="utf-8", errors="replace").read()
try:
    d = json.loads(raw)
except Exception:
    sys.stderr.write(raw)
    print("\tPARSE_ERROR\t" + ("7000" if ("7000" in raw or "not yet configured" in raw.lower()) else ""))
    sys.exit(0)
status = str(d.get("status", ""))
if status == "Invalid" or (d.get("issues") is not None and status != "Accepted"):
    status = "Invalid"
print(f"{d.get('id','')}\t{status}\t{d.get('statusCode','')}")
PYEOF
)"
  SUBMIT_ID="$(printf '%s' "$parsed" | cut -f1)"
  SUBMIT_STATUS="$(printf '%s' "$parsed" | cut -f2)"
  SUBMIT_CODE="$(printf '%s' "$parsed" | cut -f3)"
  rm -f "$json"
  return 0
}

handle_not_accepted() {
  if [[ "$SUBMIT_STATUS" == "Invalid" ]]; then
    echo "Error: notarization REJECTED with engineering issues (submission $SUBMIT_ID):" >&2
    [[ -n "$SUBMIT_ID" ]] && xcrun notarytool log "$SUBMIT_ID" "${NOTARY_ARGS[@]}" >&2 || true
    exit 3
  fi
  if [[ "$SUBMIT_CODE" == "7000" ]]; then
    echo "Notarization pending: Apple statusCode 7000 (team not yet configured for notarization)."
    echo "This is an account-level switch, not a packaging defect. Signed artifacts are kept."
    echo "Ask Apple Developer Support to enable notarization for the team, then re-run: $0 notarize"
    exit 0
  fi
  echo "Error: notarization failed (status=$SUBMIT_STATUS code=$SUBMIT_CODE)." >&2
  exit 5
}

phase_verify() {
  unlock_keychain
  echo "==> Developer ID signing + packaging (no notarization submission)..."
  bash packaging/macos/build-dmg.sh \
    --build-dir "$BUILD_DIR" --output-dir dist --sign-identity "$IDENTITY"
  echo "==> Black-box acceptance (layout / signature / real-process UI)..."
  python3 -B scripts/test-macos-ui-e2e.py --dmg "$DMG"
  echo ""
  echo "VERIFY PASS: $DMG"
  echo "流程确认无误后执行公证:  bash $0 notarize"
}

phase_notarize() {
  [[ -f "$DMG" && -f "$ZIP" ]] || { echo "Error: run '$0 verify' first (missing $DMG / $ZIP)." >&2; exit 1; }
  load_notary_creds

  echo "==> Notarizing app bundle (via $ZIP)..."
  submit_notarization "$ZIP"
  [[ "$SUBMIT_STATUS" == "Accepted" ]] || handle_not_accepted
  echo "    Accepted ($SUBMIT_ID); stapling the app inside the OTA zip..."
  local tmp; tmp="$(mktemp -d /tmp/janus-staple.XXXXXX)"
  ditto -x -k "$ZIP" "$tmp"
  xcrun stapler staple "$tmp/JanusPic.app"
  xcrun stapler validate "$tmp/JanusPic.app"
  rm -f "$ZIP"
  ditto -c -k --sequesterRsrc --keepParent "$tmp/JanusPic.app" "$ZIP"
  rm -rf "$tmp"

  echo "==> Notarizing DMG..."
  submit_notarization "$DMG"
  [[ "$SUBMIT_STATUS" == "Accepted" ]] || handle_not_accepted
  xcrun stapler staple "$DMG"
  xcrun stapler validate "$DMG"
  spctl -a -vvv -t open --context context:primary-signature "$DMG"

  echo "==> Acceptance with notarization gate..."
  python3 -B scripts/test-macos-ui-e2e.py --dmg "$DMG" --expect-notarized
  echo ""
  echo "NOTARIZED + STAPLED: $DMG (Gatekeeper 零拦截)"
}

case "$MODE" in
  verify)   phase_verify ;;
  notarize) phase_notarize ;;
  all)      phase_verify; phase_notarize ;;
esac
