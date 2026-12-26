# Strawberry Enhanced on KDE Plasma

This launcher runs the checkout's `build-dev/strawberry` on CachyOS. It leaves
`/usr/bin/strawberry`, its menu entry and file associations in place.

## First setup

Run these commands from the checkout root. Keep the checkout mounted at the
same location while the menu entry is installed. Use a normal user account.

- Start with [Strawberry's build dependencies](../../README.md), CMake,
  Ninja and GStreamer plugins for your audio formats. Use Bash, GNU coreutils,
  GNU grep and procps-ng for the wrapper and diffutils for the installer.
  The stock Strawberry package supplies the `strawberry` icon.
  Desktop error notifications use `notify-send` when available.
- Migration requires Python 3 with SQLite. For romanization, check for Python 3
  with venv and pip, plus ICU's `uconv`.
  The setup checks the Katakana-Latin transform and initializes the dictionary.
  The first install may need an internet connection and a large dictionary download.
- If the executable already exists and is current, skip the build commands.

```bash
cmake -S . -B build-dev -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-dev --target strawberry --parallel 2
```

```bash
./tools/japanese-romanization/setup.sh
./tools/daily-driver/install-launcher.sh
```

The installer creates `strawberry-enhanced.desktop` under
`${XDG_DATA_HOME:-$HOME/.local/share}/applications`. Rerunning it accepts a
matching entry and refuses edited or unrelated entries. If Plasma has not
refreshed the menu, run `kbuildsycoca6`.

**Decide whether to migrate before the first launch.** Skip migration for
an empty collection and fresh preferences. Quit all other Strawberry instances,
including tray windows. Choose **Strawberry Enhanced** from Plasma's application
menu or run the wrapper directly.

```bash
./tools/daily-driver/strawberry-enhanced
```

You can also give the wrapper music files or URLs. A second Enhanced launch
uses Strawberry's normal activation and argument forwarding. The wrapper
checks same-user Strawberry processes through procps and Linux /proc. It
requires all four XDG paths to match before forwarding and never stops a process.
Stock Strawberry and direct launches bypass that guard and can forward to
Enhanced. Avoid simultaneous startup and fully quit before switching.
Running the binary directly skips profile isolation.

## Profiles and optional one-time migration

The daily root is always `~/.local/share/strawberry-enhanced`. The wrapper
sets XDG locations only for the player and its children. The normal desktop
environment and checkout's test-profile and dev-profile are independent.
Keep the daily profile private. The wrapper rejects symlinks along the
settings and database paths and hard-linked settings, database and SQLite
sidecar files. Avoid HOME or native XDG_DATA_HOME paths containing the exact string `Strawberry`
because the player lowercases it in database paths.

| Content | Native Strawberry defaults | Relative to the daily root |
| --- | --- | --- |
| Preferences | `~/.config/strawberry/strawberry.conf` | `config/strawberry/strawberry.conf` |
| Collection and internal playlists | `~/.local/share/strawberry/strawberry/strawberry.db` | `data/strawberry/strawberry/strawberry.db` |
| Cache | `~/.cache/strawberry/strawberry` | `cache/strawberry/strawberry` |
| XDG state root | `~/.local/state` | `state` |

If you want to import personal data, quit both players completely, keep them
closed throughout and back up the native profile first. In a regular desktop
shell verify that XDG_CONFIG_HOME and XDG_DATA_HOME point to the desired
native profile or are unset. This helper supports the native Linux layout.
Only run the following command if you approve copying your settings and
database, which may contain private information.

```bash
./tools/daily-driver/migrate-profile.py --copy-original-profile
```

The full flag is required. The helper checks for a running player and SQLite
sidecars, copies just the two regular files to private staging, runs SQLite
quick_check on the copy, checks for source changes and refuses any existing
daily root. If a sidecar
exists, leave it intact and check that the native player shut down cleanly.
An existing daily profile must be backed up and moved aside manually before
retrying. There is no merge or ongoing synchronization.

The first Enhanced launch can upgrade the copied database and prompt for a
full collection rescan. You can decline and review your settings before
scanning.

No music, tags, lyrics files, external playlists, album cover directories or
wallet entries are copied or edited. Paths in the database and preferences
still point to the same files. Review collection, scanning, tag writing and
lyrics storage preferences before using them. Edits to shared music files
from either player remain visible in both. Desktop services, global shortcuts
and credentials stored outside these XDG directories may also be shared.

## Offline backups and recovery

Quit Strawberry fully and keep it closed. Check with `pgrep -u "$UID" -x strawberry`
(no matching PID, exit status 1). Use a new private directory on a volume
with enough free space. The first two copies save the native profile.
The last copy runs only if the daily profile exists.

```bash
(
  set -eu
  status=0
  pgrep -u "$UID" -x strawberry || status=$?
  [[ $status == 1 ]] || { echo 'Cannot confirm Strawberry is closed.' >&2; exit 1; }
  backup=$(mktemp -d "$HOME/strawberry-backup.XXXXXXXX")
  echo "$backup"
  cp -a "${XDG_CONFIG_HOME:-$HOME/.config}/strawberry" "$backup/native-config"
  cp -a "${XDG_DATA_HOME:-$HOME/.local/share}/strawberry" "$backup/native-data"
  if [[ -d $HOME/.local/share/strawberry-enhanced ]]; then
    cp -a "$HOME/.local/share/strawberry-enhanced" "$backup/daily"
  fi
)
```

Keep backups private. Back up music and standalone playlists separately.
To recover Enhanced, quit both players, move the existing daily directory
aside and copy the saved daily directory back to the vacant path. Never
point the stock player at a database upgraded by a newer build.

## Updating or reinstalling

Quit Enhanced, back up the daily profile and update the checkout to your
chosen revision. Rebuild with `cmake --build build-dev --target strawberry --parallel 2`.
Repeat setup after dependency changes. Uninstall the menu entry before
moving the checkout and reinstall from its new location.

After an OS reinstall, restore the build prerequisites and ICU, then repeat
first setup. Recreate the virtual environment locally. If an old or broken
environment exists, move it aside first and retain it until verification.
Setup reuses a working `~/.venvs/strawberry-romaji`, installs missing or
mismatched pins from `tools/japanese-romanization/requirements.txt` inside
that venv and runs the romanization tests. It never installs system packages.

An explicit `STRAWBERRY_ROMAJI_PYTHON` takes precedence at launch. Setup
always targets the default venv. To try another interpreter, use an absolute
path and start with the player closed.

```bash
STRAWBERRY_ROMAJI_PYTHON=/path/to/venv/bin/python ./tools/daily-driver/strawberry-enhanced
```

If the interpreter, modules or ICU are unavailable, playback and original
lyrics remain available. Check setup again if romanization is missing.
The embedded converter and its in-memory cache are unchanged.

## Verification and removal

With Strawberry closed, run `./tools/daily-driver/test.sh` for fixture checks
(requires desktop-file-utils and Python 3 with SQLite). For an interactive
check, open a track with synchronized Japanese lyrics and artwork. Enable
romanization and dynamic background, toggle expanded lyrics with Ctrl+Shift+L,
seek by clicking a timed line, then press Escape to check layout restoration.

To return to the original installation, fully quit Enhanced and run the
following from the checkout root. The uninstaller retains the daily data
and virtual environment.

```bash
./tools/daily-driver/install-launcher.sh --uninstall
/usr/bin/strawberry
```
