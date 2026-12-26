#!/usr/bin/env python3
"""Opt-in offline copy from the native Strawberry profile on Linux."""

import argparse
from contextlib import closing
import os
from pathlib import Path
import shutil
import sqlite3
import subprocess
import tempfile


def require_offline(database):
    status = subprocess.run(["pgrep", "-u", str(os.getuid()), "-x", "strawberry"],
                            stdout=subprocess.DEVNULL).returncode
    if status != 1:
        raise SystemExit("Cannot confirm Strawberry is closed. Quit all instances first.")
    for suffix in ("-wal", "-shm", "-journal"):
        if os.path.lexists(str(database) + suffix):
            raise SystemExit("SQLite sidecar present. Stop and check the original profile.")


def snapshot(files):
    result = []
    for path in files:
        if path.is_symlink() or not path.is_file():
            raise SystemExit(f"Expected a regular file at {path}")
        stat = path.stat()
        result.append((stat.st_dev, stat.st_ino, stat.st_size, stat.st_mtime_ns, stat.st_ctime_ns))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--copy-original-profile", action="store_true", required=True,
                        help="Copy personal preferences, playlists and collection before first launch")
    parser.parse_args()
    os.umask(0o077)
    home = Path.home()
    config = Path(os.getenv("XDG_CONFIG_HOME") or home / ".config")
    data = Path(os.getenv("XDG_DATA_HOME") or home / ".local/share")
    destination = home / ".local/share/strawberry-enhanced"
    if not all(path.is_absolute() for path in (home, config, data)):
        raise SystemExit("Use absolute HOME and XDG paths.")
    if "Strawberry" in str(home) or "Strawberry" in str(data):
        raise SystemExit("Strawberry would rewrite the database path. Check HOME and XDG_DATA_HOME.")
    if os.path.lexists(destination):
        raise SystemExit(f"Refusing to overwrite {destination}")

    settings = Path("strawberry/strawberry.conf")
    db = Path("strawberry/strawberry/strawberry.db")
    sources = (config / settings, data / db)
    require_offline(data / db)
    before = snapshot(sources)

    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=destination.parent) as temp:
        staged = Path(temp) / "profile"
        for source, target in zip(sources, (staged / "config" / settings, staged / "data" / db)):
            target.parent.mkdir(parents=True)
            shutil.copyfile(source, target)

        # Only open the private copy with SQLite. Never create locks or journals in the original.
        uri = (staged / "data" / db).as_uri() + "?mode=ro"
        try:
            with closing(sqlite3.connect(uri, uri=True)) as conn:
                if conn.execute("PRAGMA quick_check").fetchall() != [("ok",)]:
                    raise SystemExit("Database check failed.")
                conn.execute("SELECT 1 FROM songs LIMIT 0")
        except sqlite3.Error as error:
            raise SystemExit(f"Cannot validate copied Strawberry database: {error}") from error
        require_offline(data / db)
        if snapshot(sources) != before:
            raise SystemExit("Source profile changed during migration.")
        subprocess.run(["mv", "-T", "--no-clobber", staged, destination], check=True)
        if staged.exists():
            raise SystemExit("Destination appeared during migration. No files replaced.")
    print(f"Copied settings and database to {destination}")


if __name__ == "__main__":
    main()
