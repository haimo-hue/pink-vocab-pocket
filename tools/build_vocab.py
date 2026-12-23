#!/usr/bin/env python3
"""Build flash-resident vocabulary data for the FoloToy AI Passport word machine.

Inputs (pure data only; no third-party code is executed):
  data/raw/ecdict.csv   ECDICT (skywind3000/ECDICT, MIT) - IELTS tag + frequency
  data/ielts.tsv        editable source, generated on first run
  data/book2.tsv        editable source for book 2 (placeholder or user NCE)
  data/books.json       book names / placeholder flag

Outputs:
  data/vocab.h          structs + O(1) inline accessor (stable API)
  data/vocab_data.c     generated read-only blobs + uint32 offset tables
  data/charset.txt      every character the subset font must contain
  data/stats.json       counts / byte sizes

Usage:
  python3 build_vocab.py                  # (re)build C data from the TSVs
  python3 build_vocab.py --regen-tsv      # regenerate TSVs from ECDICT first
  python3 build_vocab.py --nce-tsv mine.tsv
        # import a user-supplied New Concept English word list as book 2.
        # Columns (tab separated, header required):
        #   word  phonetic  meaning  unit  lesson
        # phonetic/meaning may be left empty -> filled from ECDICT by word.
        # unit = book number 1..4, lesson = lesson number within the book.
        # Only word lists belong here - never lesson texts.
"""
import argparse, csv, json, re, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DATA = ROOT / "data"
ECDICT = DATA / "raw" / "ecdict.csv"

# UI strings the firmware is expected to need. Firmware authors: add any new
# UI text here and re-run, then regenerate the font (see FORMAT.md).
UI_TEXT = (
    "雅思新概念英语高频分级单词机词书选择开始学习复习进度今日已学掌握生词"
    "正确错误答对了再想想下一题上一词个第册课组级共剩余完成率连对得分"
    "设置返回确认取消退出继续重来随机顺序模式四选一拼写听写发音音量亮度"
    "电量充电关机休眠唤醒时间日期星期一二三四五六日上午下午晚上"
    "认识不认识模糊记得忘了收藏难词本错题集测试考试成绩历史记录清零"
    "太棒了加油不错继续努力全对错了正确答案是你的选择用时秒分钟小时"
    "单词释义音标词性例句难度简单中等困难全部未学学习中已掌握待复习"
    "按任意键开始长按短按上键下键左键右键确认键电源键菜单主页"
    "第一册第二册第三册第四册入门基础进阶高级核心词汇"
    "没有更多了已经是最后一个恭喜通关本组本课结束休息一下"
    "开机欢迎使用版本关于内存存储空间字库数据加载中请稍候"
    "对错是是否好坏大中小多少快慢新旧高低"
)
UI_SYMBOLS = "✓✗★☆●○→←↑↓·…—「」『』《》【】（）％：；，。、？！/0123456789"
POS_MAP = {"a": "adj", "ad": "adv", "vt": "v", "vi": "v", "n": "n", "v": "v",
           "adv": "adv", "adj": "adj", "prep": "prep", "conj": "conj",
           "pron": "pron", "num": "num", "art": "art", "int": "int",
           "aux": "aux", "pl": "n", "s": "adj", "interj": "int",
           "abbr": "abbr", "pref": "pref", "suff": "suff"}
STOP = set("""the be and of in to it that for you he with on this they at but we his from
not by she or as what their can who if would her all my about will there so when which
them some me out into just him your could than other how then its our more these no here
only those very any us over may should still too i a an am is are was were been being
do does did done have has had shall might must me him us them my your his her our their
mine yours hers ours theirs myself yourself himself herself itself ourselves themselves
who whom whose which what where when why how all any both each few more most other some
such nor not only own same so than too very can will just don should now""".split())
CJK = re.compile("[一-鿿]")


def clean_phonetic(p):
    p = (p or "").strip()
    p = p.split(";")[0].split(". ")[0]
    p = re.sub(r"\\+", "ɜ", p)
    p = (p.replace("ә", "ə").replace("є", "e").replace("ε", "e")
           .replace("^", "g").replace("@", "ə").replace("?", "")
           .replace("ɡ", "g").replace("ˈ", "'").replace("ˌ", ",")
           .replace("ː", ":"))
    p = re.sub(r"\(r\)", "", p)
    return re.sub(r"\s+", " ", p).strip(" .,-")


def width(s):
    return sum(1.0 if ord(c) > 0x2E7F else 0.55 for c in s)


def _parse_line(line):
    line = re.sub(r"^\[[^\]]*\]\s*", "", line)
    pos = ""
    m = re.match(r"^([A-Za-z]+)\.\s*", line)
    if m and m.group(1).lower() in POS_MAP:
        pos = POS_MAP[m.group(1).lower()] + ". "
        line = line[m.end():]
    glosses = []
    for g in re.split(r"[,，;；]", line):
        g = re.sub(r"\(=[^)]*\)", "", g)
        g = re.sub(r"\s+", "", g).strip(" .。\"")
        g = g.replace("(", "（").replace(")", "）")
        if g and CJK.search(g) and g not in glosses:
            glosses.append(g)
    return pos, glosses


def clean_meaning(t, max_w=18.0):
    """Short gloss for a quiz option: up to two parts of speech, first senses.

    ECDICT's first line is often not the commonest sense (give -> n. 弹性),
    so a second POS line is kept when there is one.
    """
    lines = [x.strip() for x in (t or "").replace("\\n", "\n").splitlines() if x.strip()]
    lines = [x for x in lines if not x.startswith("[")] or lines
    parsed, seen = [], set()
    for line in lines:
        pos, glosses = _parse_line(line)
        if glosses and pos not in seen:
            seen.add(pos)
            parsed.append((pos, glosses))
    if not parsed:
        return ""
    if len(parsed) == 1:
        pos, glosses = parsed[0]
        out = glosses[0]
        for g in glosses[1:4]:
            if width(pos + out + "、" + g) <= max_w:
                out += "、" + g
            else:
                break
        result = pos + out
    else:
        segs = [[pos, glosses[0], glosses[1:]] for pos, glosses in parsed[:2]]
        def render():
            return "；".join(p + g for p, g, _ in segs)
        for seg in segs:
            for g in seg[2][:2]:
                old = seg[1]
                seg[1] = old + "、" + g
                if width(render()) > max_w:
                    seg[1] = old
                    break
        result = render()
        if width(result) > max_w:
            result = segs[0][0] + segs[0][1].split("、")[0]
    if width(result) > max_w:
        cut = ""
        for c in result:
            if width(cut + c) > max_w - 1:
                break
            cut += c
        result = cut + "…"
    return result


def load_ecdict():
    if not ECDICT.exists():
        sys.exit("missing %s - download the ECDICT ecdict.csv data file first" % ECDICT)
    with ECDICT.open(encoding="utf-8", newline="") as f:
        return list(csv.DictReader(f))


def entry(r, unit=0, lesson=0):
    return {"word": r["word"].strip(), "phonetic": clean_phonetic(r["phonetic"]),
            "meaning": clean_meaning(r["translation"]), "unit": unit, "lesson": lesson}


def gen_ielts(rows):
    seen, out = set(), []
    sel = [r for r in rows if "ielts" in (r["tag"] or "").split()]
    sel.sort(key=lambda r: (int(r["frq"]) or 10**9, int(r["bnc"]) or 10**9, r["word"].lower()))
    for r in sel:
        e = entry(r)
        if e["word"].lower() in seen or not e["meaning"]:
            continue
        seen.add(e["word"].lower())
        out.append(e)
    for i, e in enumerate(out):
        e["unit"], e["lesson"] = 0, i // 20 + 1
    return out


def gen_placeholder(rows, total=3200, levels=4):
    """Frequency-graded stand-in for book 2. NOT New Concept English."""
    sel = [r for r in rows
           if r["frq"].isdigit() and int(r["frq"]) > 0
           and re.fullmatch(r"[a-z][a-z-]{1,}", r["word"])
           and r["word"] not in STOP and r["phonetic"]
           and "0:" not in (r["exchange"] or "")]
    sel.sort(key=lambda r: (int(r["frq"]), r["word"]))
    out = []
    for r in sel:
        e = entry(r)
        if e["meaning"]:
            out.append(e)
        if len(out) == total:
            break
    per = total // levels
    for i, e in enumerate(out):
        e["unit"] = min(i // per + 1, levels)
        e["lesson"] = (i % per) // 20 + 1
    return out


def import_nce(path, rows):
    by_word = {r["word"].lower(): r for r in rows}
    out, missing = [], []
    with open(path, encoding="utf-8", newline="") as f:
        for r in csv.DictReader(f, delimiter="\t"):
            w = (r.get("word") or "").strip()
            if not w:
                continue
            ref = by_word.get(w.lower(), {})
            e = {"word": w,
                 "phonetic": clean_phonetic(r.get("phonetic") or ref.get("phonetic", "")),
                 "meaning": (r.get("meaning") or "").strip() or clean_meaning(ref.get("translation", "")),
                 "unit": int(r.get("unit") or 0), "lesson": int(r.get("lesson") or 0)}
            if not e["meaning"]:
                missing.append(w)
                continue
            out.append(e)
    if missing:
        print("warning: %d words had no meaning and were skipped: %s" % (len(missing), missing[:20]))
    return out


def write_tsv(path, entries):
    with path.open("w", encoding="utf-8", newline="") as f:
        w = csv.DictWriter(f, fieldnames=["word", "phonetic", "meaning", "unit", "lesson"],
                           delimiter="\t")
        w.writeheader()
        w.writerows(entries)


def read_tsv(path):
    with path.open(encoding="utf-8", newline="") as f:
        return [{"word": r["word"], "phonetic": r["phonetic"] or "", "meaning": r["meaning"],
                 "unit": int(r["unit"] or 0), "lesson": int(r["lesson"] or 0)}
                for r in csv.DictReader(f, delimiter="\t") if r["word"]]


def blob(entries):
    """Record: u8 unit, u16 lesson (LE bytes), word\\0 phonetic\\0 meaning\\0"""
    data, offsets = bytearray(), []
    for e in entries:
        offsets.append(len(data))
        data += bytes([e["unit"] & 0xFF, e["lesson"] & 0xFF, (e["lesson"] >> 8) & 0xFF])
        for k in ("word", "phonetic", "meaning"):
            data += e[k].encode("utf-8") + b"\0"
    return bytes(data), offsets


VOCAB_H = r'''/* Vocabulary data API - see data/FORMAT.md.
 * All data is const (flash / .rodata); nothing is copied to RAM.
 * Record layout in each book blob:
 *   u8 unit, u8 lesson_lo, u8 lesson_hi, word\0, phonetic\0, meaning\0  (UTF-8)
 * offsets[i] is the byte offset of record i, so access is O(1). */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *name;          /* UTF-8 display name */
    uint32_t count;            /* number of entries */
    const uint32_t *offsets;   /* count entries */
    const uint8_t *blob;
    uint32_t blob_size;
} vocab_book_t;

typedef struct {
    const char *word;          /* points into flash, NUL terminated */
    const char *phonetic;      /* may be ""; no slashes, add / / in UI */
    const char *meaning;       /* short Chinese gloss, quiz-option length */
    uint8_t unit;              /* IELTS: 0. Book 2: book/level 1..4 */
    uint16_t lesson;           /* IELTS/placeholder: 20-word group; NCE: lesson */
} vocab_entry_t;

extern const vocab_book_t vocab_books[];
extern const uint32_t vocab_book_count;

#define VOCAB_BOOK_IELTS 0
#define VOCAB_BOOK_2     1
__PLACEHOLDER__

static inline bool vocab_get(const vocab_book_t *b, uint32_t i, vocab_entry_t *out)
{
    if (!b || !out || i >= b->count) return false;
    const uint8_t *p = b->blob + b->offsets[i];
    out->unit = p[0];
    out->lesson = (uint16_t)(p[1] | (p[2] << 8));
    out->word = (const char *)p + 3;
    out->phonetic = out->word + strlen(out->word) + 1;
    out->meaning = out->phonetic + strlen(out->phonetic) + 1;
    return true;
}

#ifdef __cplusplus
}
#endif
'''


def emit_c(books, meta):
    lines = ["/* GENERATED by tools/build_vocab.py - do not edit; edit the TSVs and re-run. */",
             '#include "vocab.h"', ""]
    stats = []
    for idx, (entries, m) in enumerate(zip(books, meta)):
        data, offsets = blob(entries)
        lines.append("static const uint32_t book%d_offsets[%d] = {" % (idx, len(offsets)))
        for i in range(0, len(offsets), 12):
            lines.append("    " + ",".join(str(x) for x in offsets[i:i+12]) + ",")
        lines += ["};", "static const uint8_t book%d_blob[%d] = {" % (idx, len(data))]
        for i in range(0, len(data), 20):
            lines.append("    " + ",".join(str(x) for x in data[i:i+20]) + ",")
        lines += ["};", ""]
        stats.append({"name": m["name"], "count": len(entries), "blob_bytes": len(data),
                      "offset_bytes": 4 * len(offsets),
                      "total_bytes": len(data) + 4 * len(offsets),
                      "no_phonetic": sum(1 for e in entries if not e["phonetic"]),
                      "placeholder": m.get("placeholder", False)})
    lines.append("const vocab_book_t vocab_books[] = {")
    for idx, (s, m) in enumerate(zip(stats, meta)):
        name = "".join(c if ord(c) < 128 else "".join("\\x%02x" % b for b in c.encode())
                       for c in m["name"])
        lines.append('    { "%s", %d, book%d_offsets, book%d_blob, %d },  /* %s */'
                     % (name, s["count"], idx, idx, s["blob_bytes"], m["name"]))
    lines += ["};", "const uint32_t vocab_book_count = %d;" % len(books), ""]
    (DATA / "vocab_data.c").write_text("\n".join(lines), encoding="utf-8")
    ph = 1 if meta[1].get("placeholder") else 0
    (DATA / "vocab.h").write_text(VOCAB_H.replace(
        "__PLACEHOLDER__",
        "/* 1 = book 2 is the frequency stand-in; do NOT label it as New Concept in UI */\n"
        "#define VOCAB_BOOK2_IS_PLACEHOLDER %d" % ph), encoding="utf-8")
    return stats


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--regen-tsv", action="store_true")
    ap.add_argument("--nce-tsv")
    a = ap.parse_args()
    DATA.mkdir(parents=True, exist_ok=True)
    meta_path = DATA / "books.json"
    if a.regen_tsv or not (DATA / "ielts.tsv").exists() or a.nce_tsv:
        rows = load_ecdict()
        if a.regen_tsv or not (DATA / "ielts.tsv").exists():
            write_tsv(DATA / "ielts.tsv", gen_ielts(rows))
        if a.nce_tsv:
            write_tsv(DATA / "book2.tsv", import_nce(a.nce_tsv, rows))
            meta = [{"name": "雅思", "tsv": "ielts.tsv"},
                    {"name": "新概念", "tsv": "book2.tsv", "placeholder": False}]
        elif a.regen_tsv or not (DATA / "book2.tsv").exists():
            write_tsv(DATA / "book2.tsv", gen_placeholder(rows))
            meta = [{"name": "雅思", "tsv": "ielts.tsv"},
                    {"name": "高频分级", "tsv": "book2.tsv", "placeholder": True}]
        else:
            meta = json.loads(meta_path.read_text(encoding="utf-8"))
        meta_path.write_text(json.dumps(meta, ensure_ascii=False, indent=2), encoding="utf-8")
    meta = json.loads(meta_path.read_text(encoding="utf-8"))
    books = [read_tsv(DATA / m["tsv"]) for m in meta]
    stats = emit_c(books, meta)
    chars = set(UI_TEXT) | set(UI_SYMBOLS)
    for entries in books:
        for e in entries:
            chars |= set(e["word"] + e["phonetic"] + e["meaning"])
    chars |= {chr(c) for c in range(0x20, 0x7F)}
    chars.discard("\t")
    chars.discard("\n")
    (DATA / "charset.txt").write_text("".join(sorted(chars)) + "\n", encoding="utf-8")
    han = [c for c in chars if "一" <= c <= "鿿"]
    result = {"books": stats, "vocab_total_bytes": sum(s["total_bytes"] for s in stats),
              "charset_chars": len(chars), "han_chars": len(han),
              "non_ascii_non_han": "".join(sorted(c for c in chars
                                                  if ord(c) > 127 and c not in han))}
    (DATA / "stats.json").write_text(json.dumps(result, ensure_ascii=False, indent=2),
                                     encoding="utf-8")
    print(json.dumps(result, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
