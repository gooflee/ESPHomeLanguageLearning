# Japanese & Korean Sentence Reader (ESPHome — Seeed Studio reTerminal Sticky)

A **100% Offline**, dual-language **Japanese & Korean Sentence Reader** built with **ESPHome** for the **Seeed Studio reTerminal Sticky** (`3.97"` `800×480` monochrome e-ink display powered by ESP32-S3 with 8 MB Octal PSRAM, 32 MB Flash, GT911 capacitive touchscreen, BQ27220 battery fuel gauge, and MicroSD card slot).

---

## Key Features

- **100% Offline Operation (No Wi-Fi Required):**
  - Runs completely standalone with no `wifi:` or `api:` blocks in [`sticky-japanese.yaml`](sticky-japanese.yaml) (default build target) or [`sticky-korean.yaml`](sticky-korean.yaml) — boots directly into the reader and never reboots searching for Wi-Fi or Home Assistant.
- **Alternating Dual-Language Display (Japanese ↔ Korean):**
  - Alternates between Japanese (`日本語の文`) and Korean (`한국어 문장`) on every advance.
  - Persists language alternation, current sentence, previous sentence history, review mode, and furigana state across deep sleep in ESP32-S3 RTC memory (`RTC_DATA_ATTR`).
- **Dynamic MicroSD Card Sentence Loading & Review Decks:**
  - Reads `/Japanese_sentences.txt` and `/Korean_sentences.txt` from the root of a FAT32-formatted MicroSD card (`SPI2`, `CS = GPIO8`, `EN = GPIO10`), showing `[外部]` / `[외장]` in the header.
  - Automatically falls back to built-in sentence decks ([`include/default_japanese_sentences.h`](include/default_japanese_sentences.h) / [`include/default_sentences.h`](include/default_sentences.h)) if no MicroSD card is inserted, showing `[内部]` / `[내장]`.
  - Saves review-marked sentences directly to `/Japanese_review_sentences.txt` and `/Korean_review_sentences.txt` on the MicroSD card.
- **Bold OpenFont Typography & Broad CJK Coverage (`NotoSansJP-Bold.ttf` & `NotoSansKR-Bold.ttf`):**
  - Uses static `wght=700` Bold TrueType fonts (`bpp: 1`) for crisp, high-contrast readability on monochrome e-paper.
  - **Japanese ([`include/japanese_glyphs.yaml`](include/japanese_glyphs.yaml)):** Includes **6,359 kanji** (all **6,355 JIS X 0208 Level 1 & Level 2** kanji + 2010 Jōyō Kanji), full Hiragana & Katakana, Japanese punctuation/symbols, full printable ASCII (`A–Z`, `a–z`, `0–9`, symbols), and full-width alphanumeric characters — letting you add new sentences to the MicroSD card without manually hunting for missing kanji.
  - **Korean ([`include/korean_glyphs.yaml`](include/korean_glyphs.yaml)):** Includes all **2,350 KS X 1001 Hangul syllables**, full printable ASCII, and full-width alphanumeric characters.
  - **Trimmed UI Fonts:** Separate lightweight 20px glyph sets ([`include/japanese_ui_glyphs.yaml`](include/japanese_ui_glyphs.yaml) and [`include/korean_ui_glyphs.yaml`](include/korean_ui_glyphs.yaml)) keep builds fast and flash usage low.
- **Auto-Scaling & Smart Line Wrapping:**
  - Dynamically scales sentences from `40px` down to `28px` for long (100+ character) sentences in both Japanese and Korean.
  - Respects Japanese *kinsoku shori* line-break rules and keeps Western alphanumeric words/acronyms (e.g., `GPS`, `1000`) intact without splitting them mid-word.
- **Tappable Furigana (Ruby Text) for Japanese:**
  - Defaults to **OFF** on every Japanese sentence (inline reading tags are cleanly stripped).
  - When a Japanese sentence has furigana annotations, a **`ふりがな`** tab appears on the top-right card border (outlined = OFF, solid black = ON).
  - **Tap anywhere inside the card** (while awake) or press the **`AI` button** (while asleep) to reveal/toggle bold `16px`/`14px` hiragana centered directly above each kanji compound.
  - Automatically resets back to **OFF** whenever the next or previous sentence appears.
- **Power-Efficient Deep Sleep & Live Battery Gauge:**
  - Stays awake for **30 seconds** (`run_duration: 30s`) for touch and button interaction, then enters deep sleep for **10 minutes** (`sleep_duration: 10min`) before automatically waking to display the next alternating sentence.
  - Reads live battery percentage and charging status (`+`) over I2C from the onboard BQ27220 fuel gauge and displays it in the top-right header.

---

## Controls & Wake Behavior

### While Asleep (Deep Sleep)

Screen touch powers down during deep sleep to maximize battery life. Use the physical side buttons to wake immediately:

| Wake Source | GPIO Pin | Action |
| :--- | :--- | :--- |
| **`AI` Button** | `GPIO 4` | Wakes on the **same sentence** and reveals/toggles **furigana** on Japanese sentences (also wakes touch for 30s) |
| **`UP` Button** | `GPIO 5` | Wakes and steps back to the **previous sentence** (furigana OFF) |
| **`DOWN` Button** | `GPIO 6` | Wakes and advances to the **next alternating sentence** (furigana OFF) |
| **10-Minute Timer** | RTC Timer | Automatically wakes and advances to the **next alternating sentence** (furigana OFF) |

### While Awake (30-Second Window)

#### Touchscreen (`GT911`)
| Screen Zone | Action |
| :--- | :--- |
| **Main Card (Japanese with furigana)** | Tap anywhere on the card to toggle **furigana ON/OFF** |
| **Main Card (Korean / plain Japanese)** | Tap left edge → Previous sentence; tap center/right → Next sentence |
| **Top Mode Badge (`全モード` / `전체 모드`)** | Toggle between **All Mode** and **Review Mode (`★ 復習` / `★ 복습`)** |
| **Bottom Left (`◀ 前へ` / `◀ 이전`)** | Step backward to the previous sentence |
| **Bottom Center (`☆ 復習 保存` / `☆ 복습 저장`)** | Toggle **★ Marked for Review** and save to MicroSD |
| **Bottom Right (`次へ ▶` / `다음 ▶`)** | Advance to the next alternating sentence |

#### Physical Side Buttons
| Physical Button | GPIO Pin | Action |
| :--- | :--- | :--- |
| **Single-press `DOWN`** | `GPIO 6` | Pick and display the next alternating sentence |
| **Single-press `UP`** | `GPIO 5` | Step backward to the previously displayed sentence (40-entry history stack) |
| **Single-press `AI / OK`** *(or **Double-press `DOWN`**)* | `GPIO 4` | Toggle **★ Marked for Review** and save to MicroSD |
| **Double-press `UP`** | `2x GPIO 5` | Toggle between **Normal Mode** and **Review Mode** |

---

## Furigana Format & Helper Script

In `Japanese_sentences.txt`, add hiragana readings inline using standard bracket notation (or explicit pipe/Aozora/brace formats):

```text
今日[きょう]はとてもいい天気[てんき]ですね。
朝[あさ]早[はや]く起[お]きて散歩[さんぽ]をしました。
食料品店[しょくりょうひんてん]のレジ係[がかり]
```

Supported inline syntaxes: `漢字[かんじ]`, `｜漢字[かんじ]`, `|漢字[かんじ]`, `漢字《かんじ》`, `｜漢字《かんじ》`, and `{漢字|かんじ}`. Plain sentences without tags display normally.

### Auto-Annotating Plain Sentences on PC
Use [`Add-Furigana.py`](Add-Furigana.py) to automatically add `[furigana]` tags to an existing plain `Japanese_sentences.txt` before copying it to your MicroSD card:

```powershell
pip install pykakasi
python .\Add-Furigana.py Japanese_sentences.txt
```

---

## Hardware Pinout Summary (`sticky-japanese.yaml` / `sticky-korean.yaml`)

| Peripheral | GPIO | Notes |
| :--- | :--- | :--- |
| **Power Latch (Critical)** | `GPIO 45`, `GPIO 46` | Driven `HIGH` at `on_boot` (`priority: 600`) so the Sticky stays powered on battery |
| **Shared SPI2 Bus** | `GPIO 13` (CLK), `GPIO 14` (MOSI), `GPIO 12` (MISO) | Shared between SSD1677 ePaper display and MicroSD slot |
| **ePaper Display (`epaper_spi`)** | `CS=GPIO15`, `DC=GPIO16`, `RST=GPIO17`, `BUSY=GPIO18`, `PWR=GPIO47` | Uses ESPHome `model: seeed-reterminal-sticky` (`800×480`, `rotation: 180`) |
| **MicroSD Card Slot** | `CS=GPIO8`, `PWR=GPIO10`, `DET=GPIO11` | Mounted dynamically via `esp_vfs_fat_sdspi_mount` and unmounted before display refresh |
| **Sensor I2C (`i2c_sensor`)** | `SCL=GPIO0`, `SDA=GPIO1` | BQ27220 battery fuel gauge (`0x55`) |
| **Touch I2C & GT911 (`i2c_touch`)** | `SCL=GPIO2`, `SDA=GPIO3`, `INT=GPIO21`, `RST=GPIO41`, `PWR=GPIO42` | Capacitive touch aligned to `rotation: 180` |
| **Charger & Piezo Buzzer** | `CHG_EN=GPIO39` (active LOW), `BUZZER=GPIO48` (`2000Hz` PWM) | Battery charging control and 30ms tactile click feedback |
| **Side Wake Buttons** | `AI=GPIO4`, `UP=GPIO5`, `DOWN=GPIO6` | Active-LOW with pull-ups and `esp32_ext1_wakeup` (`ANY_LOW`) |

---

## Project Structure

- [`sticky-japanese.yaml`](sticky-japanese.yaml) — Default offline ESPHome configuration (`Build-Firmware.ps1` / `flash.cmd` default target).
- [`sticky-korean.yaml`](sticky-korean.yaml) — Synchronized alternate configuration (identical dual-language firmware under `sticky-korean-reader`).
- [`include/sd_sentences.h`](include/sd_sentences.h) — MicroSD FAT32 reader/writer, RTC deep-sleep state manager, BQ27220 I2C battery reader, GT911 touch handler, and `800×480` UI renderer.
- [`include/japanese_canvas.h`](include/japanese_canvas.h) — Japanese OpenFont renderer with inline furigana parser, centered ruby layout, *kinsoku shori* & alphanumeric line wrapping, and auto-scaling.
- [`include/korean_canvas.h`](include/korean_canvas.h) — Korean OpenFont renderer with word wrapping and auto-scaling.
- [`include/japanese_glyphs.yaml`](include/japanese_glyphs.yaml) / [`include/korean_glyphs.yaml`](include/korean_glyphs.yaml) — Auto-generated card glyph sets (JIS X 0208 Level 1+2 + Jōyō Kanji; KS X 1001 Hangul; full ASCII & full-width Latin).
- [`include/japanese_ui_glyphs.yaml`](include/japanese_ui_glyphs.yaml) / [`include/korean_ui_glyphs.yaml`](include/korean_ui_glyphs.yaml) / [`include/japanese_furigana_glyphs.yaml`](include/japanese_furigana_glyphs.yaml) — Trimmed UI and furigana glyph lists.
- [`include/default_japanese_sentences.h`](include/default_japanese_sentences.h) / [`include/default_sentences.h`](include/default_sentences.h) — Auto-generated built-in fallback sentence arrays.
- [`data/Japanese_sentences.txt`](data/Japanese_sentences.txt) / [`data/Korean_sentences.txt`](data/Korean_sentences.txt) — Built-in sample sentence decks (UTF-8, 1 sentence per line).
- [`data/NotoSansJP-Bold.ttf`](data/NotoSansJP-Bold.ttf) / [`data/NotoSansKR-Bold.ttf`](data/NotoSansKR-Bold.ttf) — Static Bold (`wght=700`) TrueType fonts.
- [`Add-Furigana.py`](Add-Furigana.py) — Optional PC script to auto-annotate plain Japanese sentence files with `[furigana]`.
- [`Build-Firmware.ps1`](Build-Firmware.ps1) / [`build.cmd`](build.cmd) / [`flash.cmd`](flash.cmd) — Syncs fallback headers and all glyph YAML files, then compiles/flashes via ESPHome.

---

## Quick Start

### 1. Prepare the MicroSD Card
1. Format a MicroSD card (≤ 32 GB recommended) as **FAT32**.
2. Copy your UTF-8 sentence files to the root of the MicroSD card:
   - `/Japanese_sentences.txt` (1 Japanese sentence per line, optionally with `[furigana]` tags)
   - `/Korean_sentences.txt` (1 Korean sentence per line)
3. Insert the MicroSD card into the Seeed Studio reTerminal Sticky.

### 2. Install ESPHome (if not already installed)
```powershell
uv venv --python 3.12 .venv
uv pip install esphome
```

### 3. Build & Flash via USB-C
Connect your Seeed Studio reTerminal Sticky to your computer via USB-C and run:
```powershell
.\flash.cmd
```
Or using PowerShell directly:
```powershell
# Regenerate C++ fallback headers & glyph lists and flash over USB:
powershell -NoProfile -ExecutionPolicy Bypass -File .\Build-Firmware.ps1 -Run

# Or only compile the firmware binary:
powershell -NoProfile -ExecutionPolicy Bypass -File .\Build-Firmware.ps1 -Compile
```
