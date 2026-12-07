
import unittest

from romanizer import romanize


class TestRomanizer(unittest.TestCase):

    def test_basic_kanji(self):
        self.assertEqual(
            romanize("君の名前を呼ぶ"),
            "kimi no namae o yobu"
        )

    def test_particle(self):
        self.assertEqual(
            romanize("僕は夢を追いかける"),
            "boku wa yume o oikakeru"
        )

    def test_long_vowel(self):
        self.assertEqual(
            romanize("世界は美しい"),
            "sekai wa utsukushii"
        )

    def test_verb_joining(self):
        self.assertEqual(
            romanize("心の声を聞いて"),
            "kokoro no koe o kiite"
        )

    def test_english(self):
        self.assertEqual(
            romanize("Hello World"),
            "Hello World"
        )

    def test_mixed_language(self):
        self.assertEqual(
            romanize("Hello 世界"),
            "Hello sekai"
        )

    def test_multiline(self):
        self.assertEqual(
            romanize("君が好きだ\n\nHello World"),
            "kimi ga suki da\n\nHello World"
        )


if __name__ == "__main__":
    unittest.main(verbosity=2)
