#!/usr/bin/env bash
set -euo pipefail

here=$(dirname "$(realpath "${BASH_SOURCE[0]}")")
launcher="$here/strawberry-enhanced"
apps="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
entry="$apps/strawberry-enhanced.desktop"
[[ $apps == /* ]] || { echo 'Use an absolute XDG data directory.' >&2; exit 1; }

# Avoid ambiguous quoting in Desktop Entry Exec fields.
if [[ $launcher == *['"$`\']* || $launcher == *$'\n'* || $launcher == *$'\r'* ]]; then
  echo 'Unsupported characters in checkout path.' >&2
  exit 1
fi

desktop_entry() {
  cat <<END
[Desktop Entry]
Type=Application
Name=Strawberry Enhanced
Exec="${launcher//%/%%}" %U
Icon=strawberry
Terminal=false
Categories=AudioVideo;Audio;Player;Qt;
END
}

if [[ -e $entry || -L $entry ]]; then
  if [[ -L $entry || ! -f $entry ]] || ! cmp -s "$entry" <(desktop_entry); then
    echo "Refusing to change an unrelated or edited entry at $entry" >&2
    exit 1
  fi
fi

case "${1:-install}" in
  install)
    [[ -x $launcher && -x $here/../../build-dev/strawberry ]] ||
      { echo 'Build build-dev/strawberry before installing the launcher.' >&2; exit 1; }
    mkdir -p "$apps"
    if [[ ! -e $entry ]]; then
      (set -C; desktop_entry > "$entry")
    fi
    echo "Installed $entry"
    ;;
  --uninstall)
    if [[ -f $entry ]]; then
      unlink "$entry"
    fi
    echo "Launcher removed. Profile retained."
    ;;
  *) echo "Usage: $0 [install|--uninstall]" >&2; exit 2 ;;
esac
