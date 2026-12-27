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
WGPU_VERSION=v29.0.1.1
LINUX_PACKAGES="git curl unzip clang-19 lld-19 pkg-config libwayland-dev libxkbcommon-dev libxcb1-dev libxcb-randr0-dev libfreetype-dev libharfbuzz-dev libfontconfig-dev fonts-inter fonts-dejavu-core"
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

# Linux needs a compiler and the desktop development packages. This script does not use sudo.
check_linux() {
  for tool in git curl unzip; do
    command -v $tool >/dev/null || die "Install $tool first."
  done
  CLANG=
  for c in clang clang-23 clang-22 clang-21 clang-20 clang-19; do
    if command -v $c >/dev/null && [ "$($c -dumpversion | cut -d. -f1)" -ge 19 ]; then CLANG=$(command -v $c); break; fi
  done
  missing=
  for h in wayland-client.h xkbcommon/xkbcommon.h xcb/xcb.h xcb/randr.h fontconfig/fontconfig.h \
    freetype2/ft2build.h harfbuzz/hb.h; do
    [ -e "/usr/include/$h" ] || missing="$missing $h"
  done
  [ -n "$CLANG" ] || missing="$missing clang-19"
  [ -z "$missing" ] || die "Some packages are missing:$missing
On Debian or Ubuntu, run: sudo apt-get install $LINUX_PACKAGES
On another system, install the packages with the same content."
}

# The GPU library of the window. Sets BLOOD_CC to a Clang that finds it.
linux_gpu() {
  gpu=$DIR/build/wgpu-$WGPU_VERSION
  if [ ! -e "$gpu/lib/libwgpu_native.so" ]; then
    case "$(uname -m)" in
      x86_64) sum=95a4d90c071005a98d03eab348beaa6b07e16eb00d1dcdb9f8348f75eb97ec5a ;;
      *) sum=015fcdf1dbae82e614a783cc38017e5399ae0927a889fe9b69c9b664bc61b47a ;;
    esac
    rm -rf "$gpu.new"
    mkdir -p "$gpu.new"
    curl -fsSL -o "$gpu.new/wgpu.zip" "https://github.com/gfx-rs/wgpu-native/releases/download/$WGPU_VERSION/wgpu-linux-$(uname -m)-release.zip"
    echo "$sum  $gpu.new/wgpu.zip" | sha256sum -c - >/dev/null || die "The GPU library has a wrong checksum."
    unzip -q "$gpu.new/wgpu.zip" -d "$gpu.new"
    rm -rf "$gpu.new/wgpu.zip" "$gpu.new/lib/libwgpu_native.a" "$gpu"
    mv "$gpu.new" "$gpu"
  fi
  cat > "$DIR/build/wgpu-cc" <<END
#!/bin/sh
exec "$CLANG" -DUI_LINUX_HAS_WGPU=1 "-I$gpu/include" "-L$gpu/lib" "-Wl,-rpath,$gpu/lib" "\$@"
END
  chmod +x "$DIR/build/wgpu-cc"
  BLOOD_CC=$DIR/build/wgpu-cc
  export BLOOD_CC
}

main() {
  if [ "${1:-}" = --linux-packages ]; then echo "$LINUX_PACKAGES"; return; fi
  case "$(uname -sm)" in
    "Darwin arm64")
      [ "$(sw_vers -productVersion | cut -d. -f1)" -ge 15 ] || die "Retake needs macOS 15 or newer."
      xcode-select -p >/dev/null 2>&1 || die "Retake needs the Xcode Command Line Tools. Run: xcode-select --install" ;;
    "Linux x86_64" | "Linux aarch64") check_linux ;;
    *) die "Retake runs on macOS (Apple silicon), Linux (x86-64, arm64) and Windows (x86-64: use install.ps1)." ;;
  esac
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
  if [ "$(uname -s)" = Linux ]; then linux_gpu; fi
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
