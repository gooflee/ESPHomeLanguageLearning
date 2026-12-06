#!/usr/bin/env python3
"""Add inline Furigana [hiragana] annotations to a plain Japanese_sentences.txt file.

Usage:
    python Add-Furigana.py input.txt output.txt
    python Add-Furigana.py Japanese_sentences.txt  (writes Japanese_sentences_furigana.txt)

Requires 'pykakasi' (install once via: pip install pykakasi).
Lines that already contain [furigana] annotations are left untouched.
"""

import re
import sys
from pathlib import Path

KANJI_RE = re.compile(r"[\u4E00-\u9FFF\u3400-\u4DBF\u3005\u3006\u3007\u30F5\u30F6]")
ALREADY_ANNOTATED_RE = re.compile(r"[\[\{《]")


def is_kanji(ch: str) -> bool:
    return bool(KANJI_RE.match(ch))


def annotate_word(orig: str, hira: str) -> str:
    """Attach [reading] only to the kanji portion of a word (stripping shared okurigana)."""
    if not KANJI_RE.search(orig) or orig == hira:
        return orig

    # Trim matching kana prefix
    prefix = ""
    while orig and hira and not is_kanji(orig[0]) and orig[0] == hira[0]:
        prefix += orig[0]
        orig = orig[1:]
        hira = hira[1:]

    # Trim matching kana suffix (okurigana)
    suffix = ""
    while orig and hira and not is_kanji(orig[-1]) and orig[-1] == hira[-1]:
        suffix = orig[-1] + suffix
        orig = orig[:-1]
        hira = hira[:-1]

    if not orig or not hira:
        return prefix + orig + suffix

    # If the remaining core contains mixed kana (e.g. お母さん -> 母), use explicit pipe
    if any(not is_kanji(c) for c in orig):
        return f"{prefix}｜{orig}[{hira}]{suffix}"
    return f"{prefix}{orig}[{hira}]{suffix}"


def main() -> int:
    if len(sys.argv) < 2:
        print("Usage: python Add-Furigana.py <input.txt> [output.txt]")
        return 1

    try:
        import pykakasi
    except ImportError:
        print("Missing dependency 'pykakasi'. Install it with:")
        print("  pip install pykakasi")
        return 1

    src = Path(sys.argv[1])
    dst = Path(sys.argv[2]) if len(sys.argv) >= 3 else src.with_name(f"{src.stem}_furigana{src.suffix}")

    kks = pykakasi.kakasi()
    lines = src.read_text(encoding="utf-8-sig").splitlines()
    out_lines = []
    for line in lines:
        stripped = line.strip()
        if not stripped or ALREADY_ANNOTATED_RE.search(stripped):
            out_lines.append(stripped)
            continue
        parts = [annotate_word(item["orig"], item["hira"]) for item in kks.convert(stripped)]
        out_lines.append("".join(parts))

    dst.write_text("\n".join(out_lines) + "\n", encoding="utf-8")
    print(f"Wrote {len(out_lines)} furigana-annotated sentences to {dst}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
