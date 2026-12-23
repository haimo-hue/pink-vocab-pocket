# Pink Vocab Pocket

[中文](README.md) · [English](README.en.md)

An offline vocabulary companion for AI Passport: short mixed study rounds, one more try for missed words, and a separate spaced-review notebook. Includes a pink theme, alternating character artwork, date/time and battery display.

![AI cover illustration, not a device screenshot](docs/assets/pink-vocab-pocket-cover-en.png)

## Study flow

Choose **Study** (**开始学习** in the Chinese build) on the home screen. Up/Down select an answer and OK confirms. The app shows an English word, its phonetic transcription and four Chinese meanings. Incorrect answers reveal the correct meaning; press OK to continue. There is no audio pronunciation in this release, and the device interface is Chinese.

- Built-in IELTS-tagged deck: **5,040 words**. A second general high-frequency deck contains **3,200 words**, not a licensed textbook course.
- At most **20 base words** per ordinary round. Due reviews and new words interleave roughly 2:1: a full mixed round normally contains 14 reviews and 6 new words. If either supply is short, the other fills the round.
- New words mix three relative frequency bands. Frequency approximates difficulty; it is not an official proficiency grade.
- Each missed word gets one extra attempt at the end, under a separate **错题** counter. Another failure stays due instead of extending the round indefinitely.
- The home **Mistakes** (**错题集**) entry opens the current book's independent mistake notebook. Each round contains up to **10 due words**, plus one end-of-round retry per missed word.
- Successful scheduled reviews progress through **1, 2, 4, 7, 15 and 30 days**. An end-of-round correction stays at the first interval; another failure restarts the schedule. This is an interval-based review heuristic, not a measured personal forgetting curve.
- Ordinary and mistake rounds have separate saved queues. Answers are saved after every question. Older firmware did not record complete mistake history; new mistakes are collected from this release onward.

Home **词书** changes decks and **设置** changes the daily new-word goal. Hold OK to return home; hold OK on home to sleep. A study key wakes the device. It dims after 45 seconds and deep-sleeps after three idle minutes. The physical power switch performs a hard shutdown.

## Offline clock

Studying needs no network, account or API key. On a Mac, connect and wake the device, then run:

```bash
python3 tools/sync_time.py
python3 tools/sync_time.py --status
```

Wait for `USB_TIME_OK`; `valid=1` confirms a valid clock. The script does not toggle DTR/RTS and uses Python's standard library. Automatic port discovery targets macOS; another Unix system may use `--port`. Windows clock synchronization is not implemented.

After sync, study days advance at midnight in UTC+8. The RTC continues during battery-powered deep sleep, with some oscillator drift. Hard power loss requires another sync; saved word progress survives. An invalid clock is shown as `--/-- --:--`.

## Build and test

Target: FoloToy AI Passport, ESP32-C3, 8 MB flash, no PSRAM. Core controls require only the three buttons; no motion sensor is used. Standard hardware was tested; physical Motion hardware was not.

Activate **ESP-IDF 5.5.3**, then:

```bash
git clone https://github.com/haimo-hue/pink-vocab-pocket.git
cd pink-vocab-pocket
bash tools/test_vocab.sh
./tools/validate.sh --firmware
```

Generated vocabulary and font data are included, so a normal build needs no original dictionary or font download. `tools/build_vocab.py` rebuilds from the included TSV files. Font regeneration additionally requires fontTools, Node/lv_font_conv and installed Noto Sans CJK/DejaVu fonts; see the script's default paths.

## Installation and data preservation

For a first installation, flash a validated merged `FoloToy-AI-Passport-full.bin` at `0x0`. A full image replaces the bootloader and partition table; back up any existing firmware/data first. Other apps' saves are not guaranteed compatible.

For a compatible update preserving this app's progress, first verify the installed partition table and back up current NVS, then write only the matching application image at **0x20000**. Never replace this workflow with a merged flash or a chip erase. The current layout is NVS `0x9000/0x10000`, PHY `0x19000/0x1000`, factory application `0x20000/0x7e0000`.

## Verification and limitations

Build and merged-layout checks passed with ESP-IDF 5.5.3. Host tests cover mixed queues, all 8,240 vocabulary entries, interval progression, end retries, separate saved queues, legacy checkpoints and failed writes. On Standard hardware, flashing, clean boot, USB time sync, byte-for-byte preservation of learning metadata and all 5,040 active-book states, and persistence of the extended format were checked. Battery-powered deep-sleep clock retention was measured on the preceding build.

New mistake-notebook navigation/answering has not completed an exhaustive physical acceptance pass. Motion hardware, overnight rollover, low-battery behavior and measured sleep current remain unverified. This is a first preview release. The cover is an AI illustration, not a device photo or screenshot. Static checks passed with actionlint skipped offline.

## Credits

Based on [FoloToy/ai-passport](https://github.com/FoloToy/ai-passport), retaining its MIT license and BSP. Vocabulary comes from ECDICT; the subset font derives from Noto Sans CJK and DejaVu. Existing themed artwork depicts Hello Kitty and Kuromi; character rights remain with their respective owners and are excluded from the repository's MIT grant. This project is not an official collaboration. See [third-party notices](docs/assets/third-party-notices.md).

No personal device dump, study checkpoint, serial log or publisher credential is included.

## Separate English-default build

Activate ESP-IDF 5.5.3 and run `bash tools/build_english.sh`. It uses `sdkconfig.defaults.en`, writes only `build/en` and `build/firmware-en`, and leaves the Chinese firmware untouched. Both builds use identical button controls and data formats. `CONFIG_DC_UI_ENGLISH=y` selects concise English UI text with a smaller menu font; Chinese answer meanings keep the original CJK font.
