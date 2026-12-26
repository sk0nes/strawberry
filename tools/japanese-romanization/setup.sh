#!/usr/bin/env bash
set -euo pipefail
umask 077

here=$(dirname "$(realpath "${BASH_SOURCE[0]}")")
venv="$HOME/.venvs/strawberry-romaji"
python="$venv/bin/python"
unset PYTHONHOME PYTHONPATH

if ! command -v uconv >/dev/null || [[ $(printf 'カ' | uconv -x Katakana-Latin) != ka ]]; then
  echo 'ICU uconv with Katakana-Latin is required. Check the icu package.' >&2
  exit 1
fi

if [[ ! -e $venv && ! -L $venv ]]; then
  command -v python3 >/dev/null || { echo 'Python 3 with venv is required.' >&2; exit 1; }
  python3 -m venv "$venv"
fi
if [[ ! -f $venv/pyvenv.cfg || ! -x $python ]] ||
   ! "$python" -IB -c 'import os, sys
assert sys.prefix != sys.base_prefix and os.path.samefile(sys.prefix, sys.argv[1])' "$venv"; then
  echo "Invalid virtual environment. Move it aside before retrying: $venv" >&2
  exit 1
fi

# A matching installation needs neither pip downloads nor an index lookup.
requirements="$here/requirements.txt"
if ! "$python" -IB - "$requirements" <<'PY'
import sys
from importlib.metadata import PackageNotFoundError, version
from pathlib import Path

try:
    for line in Path(sys.argv[1]).read_text().splitlines():
        pin = line.partition('#')[0].strip()
        if pin:
            name, _, expected = pin.partition('==')
            if version(name) != expected:
                sys.exit(1)
except PackageNotFoundError:
    sys.exit(1)
PY
then
  "$python" -IB -m pip --isolated --require-virtualenv install -r "$requirements"
fi
"$python" -IB -c 'import fugashi, unidic_lite; fugashi.Tagger()'
"$python" -B -X utf8 "$here/test_romanizer.py"
echo "Romanization ready with $python"
