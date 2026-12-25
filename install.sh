#!/usr/bin/env bash
# hyprcode installer. Builds, then copies to ~/.local. Works on any Linux.
#   -y            say yes to everything
#   --uninstall   remove it (your settings stay)
set -eu
cd "$(dirname "$(readlink -f "$0")")"

YES=0 REMOVE=0
for a in "$@"; do
  case $a in
    -y|--yes) YES=1 ;;
    --uninstall) REMOVE=1 ;;
    -h|--help) sed -n '2,4p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "unknown option: $a (see --help)"; exit 2 ;;
  esac
done
say() { printf '\033[1;34m==>\033[0m %s\n' "$*"; }
have() { command -v "$1" >/dev/null 2>&1; }
CC=${CC:-cc}
ready() { have make && have "$CC" && printf '#define PCRE2_CODE_UNIT_WIDTH 8\n#include <pcre2.h>\nint main(void){return 0;}\n' | "$CC" -x c - -o /dev/null -lpcre2-8 2>/dev/null; }

if [ $REMOVE = 1 ]; then
  if have make; then make -s uninstall; else rm -f ~/.local/bin/hyprcode ~/.local/bin/hc ~/.local/share/applications/hyprcode.desktop; fi
  say "Removed. Settings are still in ${XDG_CONFIG_HOME:-$HOME/.config}/hyprcode"
  exit 0
fi

if ! ready; then
  if   have pacman;       then GET="pacman -S --needed gcc make pkgconf pcre2"
  elif have apt-get;      then GET="apt-get install gcc make pkg-config libc6-dev libpcre2-dev"
  elif have dnf;          then GET="dnf install gcc make pkgconf pcre2-devel"
  elif have yum;          then GET="yum install gcc make pkgconfig pcre2-devel"
  elif have zypper;       then GET="zypper install gcc make pkg-config pcre2-devel"
  elif have apk;          then GET="apk add build-base pkgconf pcre2-dev linux-headers"
  elif have xbps-install; then GET="xbps-install -S gcc make pkg-config pcre2-devel"
  elif have emerge;       then GET="emerge dev-libs/libpcre2"
  else echo "Please install: a C compiler, make, and the pcre2 development files."; exit 1; fi
  SUDO=; [ "$(id -u)" = 0 ] || { have sudo && SUDO="sudo " || { have doas && SUDO="doas " || true; }; }
  echo "Missing build tools. This gets them:  $SUDO$GET"
  if [ $YES = 0 ]; then printf 'Run it? [Y/n] '; read -r r || r=n; case $r in n*|N*) exit 1 ;; esac; fi
  $SUDO$GET
  ready || { echo "Still can't build. A compiler, make or pcre2 is missing."; exit 1; }
fi

say "Building"
make -s -j"$(nproc 2>/dev/null || echo 2)"
make -s install
say "Installed: hc"
case ":$PATH:" in *":$HOME/.local/bin:"*) ;; *) echo "Add this to ~/.profile:  export PATH=\"\$HOME/.local/bin:\$PATH\"" ;; esac
if [ -n "${WAYLAND_DISPLAY:-}" ]; then have wl-copy || echo "For copy and paste between apps, install: wl-clipboard"
elif [ -n "${DISPLAY:-}" ]; then have xclip || have xsel || echo "For copy and paste between apps, install: xclip"; fi
say "Start with: hc    Help: Alt+H"
