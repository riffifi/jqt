#!/usr/bin/env bash
# Linux: builds and runs a temporary consumer using the local framework..
set -euo pipefail
cd "$(dirname "$0")"
ject=${JECT:-ject}
fixture=$(mktemp -d)
fixture=$(realpath "$fixture")
owner=
cleanup() {
  if [[ -n $owner ]]; then kill "$owner" 2>/dev/null || true; wait "$owner" 2>/dev/null || true; fi
  rm -rf -- "$fixture"
}
trap cleanup EXIT
repo=$(realpath ..)
mkdir "$fixture/project"
cp lock-probe.ject "$fixture/project/"
cd "$fixture/project"
! grep -q '["\\]' <<< "$repo" || { echo "Unsupported repo path" >&2; exit 1; }
cat > Ject.toml <<MANIFEST
[package]
name = "jqt_lock_tests"
version = "0.1.0"
edition = "2026"
entry = "lock-probe.ject"
[dependencies]
jqt = { path = "$repo" }
[security]
trusted-native = ["jqt"]
MANIFEST
"$ject" install
mkdir "$fixture/real"
ln -s real "$fixture/alias"
ws=$fixture/real/ноты.json
probe() { "$ject" run -- "$@"; }
reject() {
  if timeout 4 "$ject" run -- "$1" >"$fixture/err" 2>&1; then
    echo "expected rejection: $1" >&2; exit 1
  fi
  grep -F "$2" "$fixture/err"
}
start() {
  local gate=$1
  "$ject" run -- "$ws" "$gate" >"$fixture/owner.log" 2>&1 &
  owner=$!
  for ((i=0;i<200;++i)); do
    if [[ -f $gate.ready ]]; then break; fi
    if ! kill -0 "$owner" 2>/dev/null; then cat "$fixture/owner.log"; return 1; fi
    sleep .02
  done
  [[ $(cat "$gate.ready") == "$ws" ]]
}
start "$fixture/close"
reject "$fixture/alias/ноты.json" 'workspace is already open'
[[ ! -e $ws ]]
probe "$fixture/real/other.json"
printf original > "$ws"
ln -s 'real/ноты.json' "$fixture/notebook-link"
reject "$fixture/notebook-link" 'workspace is already open'
[[ $(cat "$ws") == original ]]
touch "$fixture/close"; wait "$owner"; owner=
[[ $(probe "$fixture/notebook-link") == "$ws" ]]
start "$fixture/kill"
kill -KILL "$owner"; wait "$owner" 2>/dev/null || true; owner=
[[ $(probe "$ws") == "$ws" ]]
ln "$ws" "$fixture/hardlink"
reject "$fixture/hardlink" 'hard-link aliases'
ln -s missing "$fixture/dangling"
reject "$fixture/dangling" 'dangling symlink'
reject "$fixture/any.jqt-lock" 'reserved'
reject "$fixture/does-not-exist/notes.json" 'existing directory'
long=$(printf '%0255d' 0)
[[ $(probe "$fixture/real/$long") == "$fixture/real/$long" ]]
echo "JQt workspace lock passed"
