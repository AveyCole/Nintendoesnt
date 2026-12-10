# Nintendoesn't

**A 60 FPS 3D Cover Flow, Per-Game Profile, Wiimote IR & 4:3 CRT-tuned fork of [FIX94/Nintendont](https://github.com/FIX94/Nintendont).**

> *"Does what Nintendont doesn't."*

**Nintendoesn't** adds a modern, responsive, hardware-GX **3D Cover Flow** frontend directly alongside the official upstream Nintendont kernel/loader (`loader/loader.dol`), handing off games seamlessly via an inline MEM2 DOL chainloader using official `NIN_CFG` (`v0x0000000B`) autoboot arguments — so you get 100% of upstream Nintendont's legendary GameCube compatibility without touching a single line of its proven kernel.

---

## Features Added in Nintendoesn't (`nintendoesnt/`)

- **60 FPS 3D Cover Flow Shelf** — Smooth spring-animated 3D GameCube DVD cases with glossy studio floor reflections, generous 4:3 CRT overscan-safe margins, and a 17-slot background LRU cover cache.
- **Interactive 360° 3D Case Inspect + Sliding Mini-Disc** — Press `+` (or click `[+] 3D FLIP`) to spin any GameCube case 360° using the D-Pad or by **tilting your Wiimote**, flip Front ↔ Back with `A`, and slide out the spinning circular GameCube mini-disc (`2`). Auto-fetches full wrap-around box art (`coverfull`) and mini-disc art (`disc`) from GameTDB on demand.
- **Wiimote IR Motion Pointer + A–Z Quick-Jump Bar** — Point at the left/right edges to glide through large 100+ game libraries, click any letter on the `# A–Z` scrubber (or tap `D-Pad Up/Down` to jump letter-by-letter), and click filter tabs directly.
- **Per-Game Settings Profiles (`sd:/apps/nintendoesnt/profiles/<ID6>.ini`)** — Override settings per game without changing your global `nincfg.bin`:
  - Video Mode (`Auto`, `Force NTSC`, `Force PAL60`, `Force 480p`)
  - **CRT Sharp Mode** (`NIN_VID_FORCE_DF` — Force Deflicker OFF for razor-sharp 480i/480p!)
  - Video Width (`Auto`, `640px`–`720px`), Force Widescreen (16:9)
  - GameCube BIOS Intro (`ipl.bin` auto-detection & per-game Skip/Play toggle)
  - Native Control (GC Ports), Memory Card Emulation & Multi-Card, Ocarina/Gecko Cheats
- **Automatic Multi-Disc Grouping** — Collapses 2-disc games into one cover with a `[2 DISCS]` badge and opens a clean **Disc 1 / Disc 2** picker on launch.
- **Favorites, Recently Played & Smart Filters** — Star favorites (`*FAV`), sort by `RECENT` play history, or filter by `2-DISC` and `SAVES`.
- **Memory Card Save Badges & 1-Button SD Backups** — Detects `/saves/<ID4>.raw` files (`[MEM]` badge) and backs up individual saves or your entire `/saves/` folder to `sd:/saves_backup/` in one click.
- **Ocarina / Gecko Cheat Badges & Auto-Wiring** — Detects `/codes/<ID6>.gct` (`[GCT]` badge) and automatically wires `NIN_CFG_CHEAT_PATH` when cheats are enabled.
- **Built-In GameTDB Wi-Fi Cover Downloader** — Press `2` (or `Y` on GameCube) to batch-download missing box art over Wi-Fi directly to SD.
- **48 kHz Synthesized GameCube Menu Audio** — Soft cube-ticks, case-flip chimes, launch chord, and subtle ambient pad (muteable in Global Settings).

---

## Quick Installation (Drag & Drop)

1. Download **`Nintendoesnt_SD.zip`** from the [Releases](https://github.com/AveyCole/Nintendoesnt/releases) page.
2. Extract the `apps/` folder directly onto the root of your Wii SD card so you have:
   ```text
   sd:/apps/nintendoesnt/boot.dol         (Nintendoesn't 3D Cover Flow frontend)
   sd:/apps/nintendoesnt/nintendont.dol   (Official FIX94/Nintendont backend)
   sd:/apps/nintendoesnt/meta.xml
   sd:/apps/nintendoesnt/icon.png
   ```
3. Put your GameCube games in `/games/` (ISO, GCM, CISO, or FST — same layout as Nintendont).
4. Launch **Nintendoesn't** from The Homebrew Channel!

*(Already have covers in `/images/`, `/apps/usbloader_gx/images/`, or `/apps/nintendont/covers/`? Nintendoesn't automatically finds and loads them!)*

---

## Controls

| Wiimote / Classic / GameCube | Action |
|---|---|
| **`Left` / `Right`** *(or Wiimote IR edge glide)* | Slide through 3D Cover Flow |
| **`Up` / `Down`** *(or click A–Z bar)* | Jump to Previous / Next Starting Letter (`# A–Z`) |
| **`A`** *(or click center cover)* | Launch Game *(opens Disc 1 / Disc 2 picker on 2-disc games)* |
| **`+`** *(GC `R`)* | Open **360° 3D Case Inspect** (`A` Flip 180°, `Left/Right/Tilt` Spin, `2` Slide Disc) |
| **`-`** *(GC `L`)* | Cycle Filter (`ALL` → `*FAV` → `RECENT` → `2-DISC` → `SAVES`) |
| **`1`** *(GC `X`)* | **Per-Game Profile**, Favorite Toggle, Cheats & Save Backup |
| **`2`** *(GC `Y`)* | Batch-Download Missing Covers from GameTDB over Wi-Fi |
| **`B`** | **Global Settings**, Backup All Saves, or Open Classic Nintendont Menu |
| **`HOME`** *(GC `Start`)* | Exit to Homebrew Channel |

---

## Building from Source

### Building the Nintendoesn't Frontend (`nintendoesnt/`)
Builds cleanly on modern **devkitPro** (`devkitPPC` + `libogc 2.x`) — BearSSL is bundled in `nintendoesnt/third_party/bearssl/`:

- **Windows (PowerShell):**
  ```powershell
  powershell -ExecutionPolicy Bypass -File nintendoesnt\build.ps1
  ```
- **Linux / macOS / WSL:**
  ```bash
  make -C nintendoesnt
  ```

### Building Upstream Nintendont Core (`loader/` & `kernel/`)
Upstream Nintendont retains its original `Build.bat` / `Build.sh` toolchain requirements (**devkitARM r53-1**, **devkitPPC r35-2**, **libOGC 1.8.23-1**). See upstream notes below.

---

## Credits & Upstream Nintendont

**Nintendoesn't** is a fork of [FIX94/Nintendont](https://github.com/FIX94/Nintendont). Huge credit to **FIX94**, **crediar**, **gerbilsoft**, **JoostinOnline**, **GreyRogue**, and all Nintendont contributors for making GameCube playback on Wii and vWii possible.

### Upstream Nintendont Highlights
* Full-speed loading from SD or USB (1:1 ISO, shrunken GCM/ISO, CISO, FST, and retail optical discs on Wii)
* Memory card emulation, disc audio streaming, Bluetooth / USB HID / official GameCube Adapter support, BBA emulation ([BBA_Readme.md](BBA_Readme.md)), cheat codes, disc switching, and reset combos (`R + Z + Start` / `R + Z + B + D-Pad Down`)
