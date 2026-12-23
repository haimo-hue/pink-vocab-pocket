#!/usr/bin/env python3
"""Generate the LVGL subset font from data/charset.txt.

System open fonts only:
  Noto Sans CJK SC (SIL OFL 1.1)  - Han + CJK punctuation
  DejaVu Sans (free license)      - ASCII + IPA (Noto CJK lacks ŋɒɔəɜɪʃʊʌʒ etc.)
Requires: python3-fonttools, node/npx (lv_font_conv is fetched by npx).
Output: data/lv_font_vocab_16.c  (16 px, 4 bpp, uncompressed, no kerning)
"""
import subprocess, sys
from pathlib import Path
from fontTools.ttLib import TTCollection

ROOT = Path(__file__).resolve().parent.parent
DATA = ROOT / "data"
TTC = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"
DEJAVU = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
SC = DATA / "raw" / "NotoSansCJKsc-Regular.otf"
IPA_AND_SIGNS = "·æðŋɑɒɔəɚɜɪʃʊʌʒθ—…←↑→↓○●★☆✓✗"

if not SC.exists():
    coll = TTCollection(TTC)
    for f in coll.fonts:
        if f["name"].getDebugName(6) == "NotoSansCJKsc-Regular":
            f.save(str(SC))
            break
    else:
        sys.exit("Noto Sans CJK SC not found in " + TTC)

chars = (DATA / "charset.txt").read_text(encoding="utf-8").strip("\n")
latin = "".join(c for c in IPA_AND_SIGNS if c in chars)
cjk = "".join(c for c in chars if ord(c) > 0x7E and c not in latin)
print("DejaVu: ASCII 0x20-0x7E + %d signs; Noto SC: %d glyphs" % (len(latin), len(cjk)))

cmd = ["npx", "-y", "lv_font_conv", "--size", "16", "--bpp", "4",
       "--format", "lvgl", "--no-compress", "--no-kerning",
       "--lv-font-name", "lv_font_vocab_16",
       "--font", DEJAVU, "-r", "0x20-0x7E", "--symbols", latin,
       "--font", str(SC), "--symbols", cjk,
       "-o", str(DATA / "lv_font_vocab_16.c")]
subprocess.run(cmd, check=True)
print("wrote", DATA / "lv_font_vocab_16.c")
