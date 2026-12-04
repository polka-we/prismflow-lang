#!/bin/sh
# Prismflow installer: curl -fsSL https://polka-we.github.io/prismflow-lang/install.sh | sh
# Installs `prismflow` (interpreter) and `prismcheck` (static checker).
# Linux x86_64/aarch64 (glibc): downloads a prebuilt binary. Termux, macOS, others: builds from source (needs a C compiler and make).
# Variables: PREFIX (install prefix), PRISMFLOW_FROM_SOURCE=1 (always build), PRISMFLOW_TARBALL (source archive URL).
set -eu
REPO=polka-we/prismflow-lang
say() { printf '%s\n' "$*"; }
die() { printf 'error: %s\n' "$*" >&2; exit 1; }

# Where to install
if [ -n "${PREFIX:-}" ]; then BIN="$PREFIX/bin"
elif [ -d /data/data/com.termux/files/usr/bin ]; then BIN=/data/data/com.termux/files/usr/bin
elif [ -w /usr/local/bin ]; then BIN=/usr/local/bin
else BIN="$HOME/.local/bin"; fi
mkdir -p "$BIN"
# copy next to the target and rename: replacing a program that is running right now (a bot) works, plain cp fails with "Text file busy"
put() { cp "$1" "$2.new" && chmod +x "$2.new" && mv -f "$2.new" "$2"; }

# Temp dir: /tmp does not exist everywhere (e.g. Termux), so try several places
mk_tmp() {
  for d in "${TMPDIR:-}" "${PREFIX:+$PREFIX/tmp}" /data/data/com.termux/files/usr/tmp /tmp "${HOME:-}/.cache" "${HOME:-}"; do
    [ -n "$d" ] && [ -d "$d" ] && [ -w "$d" ] || continue
    t=$(mktemp -d "$d/prismflow.XXXXXX" 2>/dev/null) && [ -d "$t" ] && { echo "$t"; return 0; }
    t="$d/prismflow.$$"; mkdir "$t" 2>/dev/null && { echo "$t"; return 0; }
  done
  return 1
}
TMP=$(mk_tmp) || die "cannot create a temporary directory (set TMPDIR to a writable folder)"
trap 'rm -rf "$TMP"' EXIT
OS=$(uname -s); ARCH=$(uname -m)
TERMUX=0; [ -d /data/data/com.termux ] && TERMUX=1

fetch() { # url file
  if command -v curl >/dev/null 2>&1; then curl -fsSL "$1" -o "$2"
  elif command -v wget >/dev/null 2>&1; then wget -qO "$2" "$1"
  else die "curl or wget is required"; fi
}

try_binary() {
  [ "${PRISMFLOW_FROM_SOURCE:-0}" = 1 ] && return 1
  [ "$TERMUX" = 1 ] && return 1          # Android uses another libc: build locally
  [ "$OS" = Linux ] || return 1
  case "$ARCH" in x86_64|amd64) A=x86_64;; aarch64|arm64) A=aarch64;; *) return 1;; esac
  B="https://github.com/$REPO/releases/latest/download"
  say "Downloading prebuilt binaries ($A)..."
  fetch "$B/prismflow-linux-$A" "$TMP/prismflow" 2>/dev/null || return 1
  fetch "$B/prismcheck-linux-$A" "$TMP/prismcheck" 2>/dev/null || return 1
  chmod +x "$TMP/prismflow" "$TMP/prismcheck"
  "$TMP/prismflow" -e 'print(1)' >/dev/null 2>&1 || return 1   # does it run here?
  put "$TMP/prismflow" "$BIN/prismflow"; put "$TMP/prismcheck" "$BIN/prismcheck"
}

build_source() {
  CC_=${CC:-cc}
  command -v "$CC_" >/dev/null 2>&1 || { [ "$TERMUX" = 1 ] && die "no C compiler. Run: pkg install clang make"; die "no C compiler (cc). Install gcc or clang"; }
  command -v make >/dev/null 2>&1 || { [ "$TERMUX" = 1 ] && die "make not found. Run: pkg install make"; die "make not found"; }
  command -v tar >/dev/null 2>&1 || die "tar not found"
  say "Building from source..."
  fetch "${PRISMFLOW_TARBALL:-https://github.com/$REPO/archive/refs/heads/main.tar.gz}" "$TMP/src.tar.gz"
  tar -xzf "$TMP/src.tar.gz" -C "$TMP"
  D=$(ls -d "$TMP"/*/ | head -1)
  make -C "${D}c" CFLAGS="-O2 -std=c99 -w" >/dev/null
  put "${D}c/prism" "$BIN/prismflow"; put "${D}c/prismcheck" "$BIN/prismcheck"
}

try_binary || build_source
chmod +x "$BIN/prismflow" "$BIN/prismcheck"
say "Installed: $BIN/prismflow, $BIN/prismcheck"
case ":$PATH:" in *":$BIN:"*) ;; *) say "Add to PATH:  export PATH=\"$BIN:\$PATH\"";; esac
say "Try:  prismflow -e 'print(\"hello\")'   or   prismflow program.pr"
