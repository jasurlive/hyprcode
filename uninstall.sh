#!/usr/bin/env bash
# Removes hyprcode and everything it saved: settings, history, backups of unsaved files.
# Shows the list and asks first.
#   -y            don't ask
set -eu
cd "$(dirname "$(readlink -f "$0")")"

YES=0
for a in "$@"; do
  case $a in
    -y|--yes) YES=1 ;;
    -h|--help) sed -n '2,4p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "unknown option: $a (see --help)"; exit 2 ;;
  esac
done
say() { printf '\033[1;34m==>\033[0m %s\n' "$*"; }
have() { command -v "$1" >/dev/null 2>&1; }

if have pgrep && pgrep -u "$(id -u)" -x 'hc|hyprcode' >/dev/null; then echo "hyprcode is running. Save your files and close it first."; exit 1; fi
P=${PREFIX:-$HOME/.local} FOUND=()
for f in "$P/bin/hyprcode" "$P/bin/hc" "$P/share/applications/hyprcode.desktop" \
         "${XDG_CONFIG_HOME:-$HOME/.config}/hyprcode" "${XDG_STATE_HOME:-$HOME/.local/state}/hyprcode" "$PWD/build" "$PWD/hyprcode"; do
  [ "$f" = "$P/bin/hc" ] && [ "$(readlink "$f")" != hyprcode ] && continue      # somebody else's hc
  if [ -e "$f" ] || [ -L "$f" ]; then FOUND+=("$f"); fi
done
if [ ${#FOUND[@]} = 0 ]; then say "Nothing to remove"; exit 0; fi
echo "This deletes for good, settings and backups of unsaved files included:"
printf '  %s\n' "${FOUND[@]}"
if [ $YES = 0 ]; then printf 'Delete? [y/N] '; read -r r || r=n; case $r in y|Y|yes) ;; *) echo "Nothing was removed."; exit 1 ;; esac; fi
rm -rf -- "${FOUND[@]}"
say "Removed. This folder is all that's left: $PWD"
case "$(git config --global core.editor 2>/dev/null || true)" in hc|hyprcode) echo "Git still uses it as the editor. To undo:  git config --global --unset core.editor" ;; esac
