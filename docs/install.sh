#!/bin/sh
# Installs Retake: https://github.com/nodetool-ai/retake
#
#   curl -fsSL https://nodetool-ai.github.io/retake/install.sh | sh
#
# It does four things and needs no password:
#   1. Installs the Blood compiler to ~/.blood, only if version 0.0.25 is missing.
#   2. Puts the source in ~/retake (set RETAKE_DIR for another folder).
#   3. Builds two programs in ~/retake/build.
#   4. Links the skill for your agent in ~/.agents/skills and ~/.claude/skills.
# Run it again to update.
set -eu

BLOOD_VERSION=0.0.25
REPO=${RETAKE_REPO:-https://github.com/nodetool-ai/retake.git}

say() { printf '%s\n' "$*"; }
die() { printf 'retake: %s\n' "$*" >&2; exit 1; }

link_skill() {
  skills=$1
  link=$skills/retake
  mkdir -p "$skills"
  if [ -e "$link" ] && [ ! -L "$link" ]; then
    say "  $link is a folder of yours. I left it alone."
    return
  fi
  rm -f "$link"
  ln -s "$DIR" "$link"
  say "  $link"
}

main() {
  [ "$(uname -sm)" = "Darwin arm64" ] || die "Retake needs a Mac with Apple silicon."
  [ "$(sw_vers -productVersion | cut -d. -f1)" -ge 15 ] || die "Retake needs macOS 15 or newer."
  xcode-select -p >/dev/null 2>&1 || die "Retake needs the Xcode Command Line Tools. Run: xcode-select --install"
  [ -n "${HOME:-}" ] || die "HOME is not set."
  DIR=${RETAKE_DIR:-$HOME/retake}
  # Started from a copy of Retake: use that copy.
  if [ -z "${RETAKE_DIR:-}" ] && [ -f ./cli/main.blood ] && [ -f ./docs/install.sh ]; then DIR=$(pwd -P); fi

  blood=$HOME/.blood/toolchains/v$BLOOD_VERSION/blood
  if [ ! -x "$blood" ]; then
    say "Installing the Blood compiler $BLOOD_VERSION"
    tmp=$(mktemp -d)
    trap 'rm -rf "$tmp"' EXIT
    curl -fsSL -o "$tmp/install.sh" "https://raw.githubusercontent.com/anomalyco/blood/v$BLOOD_VERSION/tools/install/install.sh"
    # A Blood that is already there stays the default.
    if [ -e "$HOME/.blood/bin/blood" ]; then
      sh "$tmp/install.sh" --version "$BLOOD_VERSION" --no-default >/dev/null
    else
      sh "$tmp/install.sh" --version "$BLOOD_VERSION" >/dev/null
    fi
  fi

  if [ "$DIR" = "$(pwd -P)" ]; then
    say "Using this copy: $DIR"
  elif [ -d "$DIR/.git" ]; then
    say "Updating $DIR"
    git -C "$DIR" pull --quiet --ff-only || die "Could not update $DIR. Your changes there are safe. Commit or move them, then run this again."
  elif [ -e "$DIR" ]; then
    die "$DIR exists and is not Retake. Set RETAKE_DIR to another folder."
  else
    say "Downloading Retake to $DIR"
    git clone --quiet --depth 1 "$REPO" "$DIR"
  fi

  say "Building (less than a minute)"
  cd "$DIR"
  mkdir -p build
  "$blood" pkg fetch >/dev/null
  "$blood" build --release retake.cli.main -o build/retake >/dev/null
  # A window that is open keeps its old program.
  "$blood" build --release retake.app.main -o build/retake-app.new >/dev/null
  mv build/retake-app.new build/retake-app

  say "Linking the skill"
  link_skill "$HOME/.agents/skills"
  if [ -d "$HOME/.claude" ]; then link_skill "$HOME/.claude/skills"; fi

  say ""
  say "Retake is ready. It is in $DIR"
  say "Start a new agent session and say: open Retake"
}

main "$@"
