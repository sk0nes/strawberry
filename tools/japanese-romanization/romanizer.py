
import re
import sys
import subprocess
import unicodedata

from fugashi import Tagger


tagger = Tagger()

JAPANESE_PATTERN = re.compile(
    r"[\u3041-\u309f\u30a1-\u30fa\u30fc"
    r"\u3400-\u4dbf\u4e00-\u9fff々]+"
)


def kana_to_romaji(text):
    """Mengubah Kana menjadi Romaji menggunakan ICU."""

    result = subprocess.run(
        ["uconv", "-x", "Katakana-Latin"],
        input=text,
        capture_output=True,
        encoding="utf-8",
        check=True
    )

    romaji = result.stdout

    # Normalisasi vokal panjang.
    romaji = unicodedata.normalize("NFD", romaji)
    romaji = re.sub(r"([aeiou])\u0304", r"\1\1", romaji)
    romaji = unicodedata.normalize("NFC", romaji)

    # Koreksi beberapa hasil transliterasi ICU.
    romaji = re.sub(r"([kgr])i~y", r"\1y", romaji)
    romaji = romaji.replace("ji~y", "j")

    return romaji


def romanize_japanese(text):
    """Menganalisis dan mengonversi teks Jepang."""

    groups = []
    previous_pos = None

    for word in tagger(text):
        surface = word.surface
        feature = word.feature

        pos = getattr(feature, "pos1", None)
        kana = getattr(feature, "kana", None)
        pron = getattr(feature, "pron", None)

        # Gunakan Kana agar vokal panjang tetap terjaga.
        reading = kana if kana not in (None, "", "*") else surface

        # Gunakan pelafalan sebenarnya untuk partikel tertentu.
        if pos == "助詞" and surface in ("は", "を", "へ"):
            if pron not in (None, "", "*"):
                reading = pron

        # Gabungkan kata kerja dan kata bantu.
        should_join = (
        (
            pos == "助動詞"
            and surface not in ("だ", "です", "でしょう", "だろう")
        )
            or (
            surface in ("て", "で")
            and previous_pos in ("動詞", "形容詞", "助動詞")
        )
    )

        if groups and should_join:
            groups[-1] += reading
        else:
            groups.append(reading)

        previous_pos = pos

    return kana_to_romaji(" ".join(groups))


def romanize(text):
    """Konversi teks Jepang tanpa mengubah teks lainnya."""

    return JAPANESE_PATTERN.sub(
        lambda match: romanize_japanese(match.group()),
        text
    )


if __name__ == "__main__":
    if len(sys.argv) > 1:
        print(romanize(" ".join(sys.argv[1:])))
    else:
        sys.stdout.write(romanize(sys.stdin.read()))
