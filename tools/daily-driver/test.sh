#!/usr/bin/env bash
# Exercise installation, argument forwarding and migration using only fixtures.
set -euo pipefail
here=$(dirname "$(realpath "${BASH_SOURCE[0]}")")
sandbox=$(mktemp -d)
trap 'rm -rf -- "$sandbox"' EXIT
export HOME="$sandbox/home"
export XDG_DATA_HOME="$HOME/stock/data" XDG_CONFIG_HOME="$HOME/stock/config"
unset DBUS_SESSION_BUS_ADDRESS STRAWBERRY_ROMAJI_PYTHON
repo="$sandbox/checkout with spaces"
mkdir -p "$repo/tools" "$repo/build-dev"
cp -r "$here" "$repo/tools/"
cat > "$repo/build-dev/strawberry" <<'PLAYER'
#!/usr/bin/env bash
set -eu
base="$HOME/.local/share/strawberry-enhanced"
[[ $XDG_DATA_HOME == "$base/data" && $XDG_CONFIG_HOME == "$base/config" ]]
[[ $XDG_CACHE_HOME == "$base/cache" && $XDG_STATE_HOME == "$base/state" ]]
[[ $STRAWBERRY_ROMAJI_PYTHON == "$1" && $2 == "song with spaces" ]]
PLAYER
chmod +x "$repo/build-dev/strawberry"
cd "$sandbox"
install="$repo/tools/daily-driver/install-launcher.sh"
launch="$repo/tools/daily-driver/strawberry-enhanced"
entry="$XDG_DATA_HOME/applications/strawberry-enhanced.desktop"
daily="$HOME/.local/share/strawberry-enhanced"
migrate="$here/migrate-profile.py"
refuse() {
  if "$@"; then echo "Unexpected success: $*" >&2; exit 1; fi
}

"$install"
"$install"
desktop-file-validate "$entry"
grep -Fqx "Exec=\"$launch\" %U" "$entry"
"$install" --uninstall
"$install" --uninstall
[[ ! -e $entry ]]
echo 'unrelated' > "$entry"
refuse "$install"
refuse "$install" --uninstall
[[ $(cat "$entry") == unrelated ]]

conf="$XDG_CONFIG_HOME/strawberry/strawberry.conf"
db="$XDG_DATA_HOME/strawberry/strawberry/strawberry.db"
mkdir -p "$(dirname "$conf")" "$(dirname "$db")"
echo '[Context]' > "$conf"
python3 -c 'import sqlite3, sys
sqlite3.connect(sys.argv[1]).executescript("CREATE TABLE songs(title); CREATE TABLE playlists(name);")' "$db"
sha256sum "$conf" "$db" > original.sha256
refuse "$migrate"
refuse "$migrate" --copy
for suffix in -wal -shm -journal; do
  touch "$db$suffix"
  refuse "$migrate" --copy-original-profile
  unlink "$db$suffix"
done
mv "$db" "$db.good"
echo invalid > "$db"
refuse "$migrate" --copy-original-profile
unlink "$db"
ln -s "$db.good" "$db"
refuse "$migrate" --copy-original-profile
unlink "$db"
mv "$db.good" "$db"
[[ ! -e $daily ]]
# A short-lived stand-in for a player with a different configuration.
cp "$(command -v sleep)" strawberry
# Matching the data path alone must not authorize a different configuration.
XDG_DATA_HOME="$daily/data" ./strawberry 1 &
pid=$!
sleep 0.1
refuse "$launch" "$HOME/.venvs/strawberry-romaji/bin/python" "song with spaces"
refuse "$migrate" --copy-original-profile
[[ ! -e $daily && -d /proc/$pid ]]
wait "$pid"
mkdir -p "$HOME/.local/share"
ln -s "$HOME/missing" "$daily"
refuse "$migrate" --copy-original-profile
[[ -L $daily ]]
unlink "$daily"
"$migrate" --copy-original-profile
refuse "$migrate" --copy-original-profile
cmp "$db" "$daily/data/strawberry/strawberry/strawberry.db"
cmp "$conf" "$daily/config/strawberry/strawberry.conf"
"$launch" "$HOME/.venvs/strawberry-romaji/bin/python" "song with spaces"
STRAWBERRY_ROMAJI_PYTHON=/custom/python "$launch" /custom/python "song with spaces"
daily_db="$daily/data/strawberry/strawberry/strawberry.db"
mv "$daily_db" "$daily_db.good"
ln "$db" "$daily_db"
refuse "$launch" "$HOME/.venvs/strawberry-romaji/bin/python" "song with spaces"
unlink "$daily_db"
mv "$daily_db.good" "$daily_db"
mv "$daily/config/strawberry" "$daily/config/saved"
ln -s "$XDG_CONFIG_HOME/strawberry" "$daily/config/strawberry"
refuse "$launch" "$HOME/.venvs/strawberry-romaji/bin/python" "song with spaces"
sha256sum --check original.sha256
echo 'Daily driver checks passed.'
