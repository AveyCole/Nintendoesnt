# Nintendoesn't

[Support on Ko-fi](https://ko-fi.com/aveycole) | [Buy Me a Coffee](https://buymeacoffee.com/aveycole)

**An OG Wii-styled 60 FPS 3D Cover Flow, Online BBA Multiplayer, Per-Game Profile & 4:3 CRT-tuned fork of [FIX94/Nintendont](https://github.com/FIX94/Nintendont).**

> *"Does what Nintendont doesn't."*

**Nintendoesn't v3.0** is a **100% standalone, single-`boot.dol` drop-in replacement** for Nintendont — no separate `/apps/Nintendont/` installation needed! It wraps a custom-patched Nintendont GameCube kernel directly inside `boot.dol` with an authentic **OG Wii System Menu visual interface**, **built-in Online BBA Multiplayer + Bridgeless Wii-to-Wii UDP LAN Relay**, and an installable **Wii Home Menu Forwarder Channel (`NDNT`)**.

---

## What's New in Nintendoesn't v3.0

- **Authentic OG Wii System Menu Visual Design** — Luminous porcelain-white & cool silver backdrop with classic Wii horizontal pinstripes, glossy rounded pill buttons, frosted glass modal cards, glowing **Wii Cyan (`#00A8E8`)** highlights, OG Wii white/cyan IR pointer, and reflective gallery Cover Flow floor.
- **Built-In Nintendoesn't Online & BBA Multiplayer Hub (`[2] ONLINE`)**:
  - Full **Broadband Adapter (BBA) Emulation** & **Wii Network Profile (Slot 1/2/3)** toggles globally and per-game.
  - Auto-detects all 6 native GameCube BBA titles (`[BBA LAN]` / `[BBA NET]` badges + `BBA` filter tab): *Mario Kart: Double Dash!!*, *Kirby Air Ride*, *1080° Avalanche*, *Phantasy Star Online Ep. I & II*, *PSO Ep. III*, and *Homeland*.
  - **Live Room Browser**, **4-Letter Room Codes**, and an **OG Wii On-Screen Keyboard** (Wiimote IR + D-Pad).
  - **1-Click Built-In BBA Helper Cheats** — Auto-generates FIX94's official `1080° Avalanche` Wait-for-Connection and `PSO` US-QWERTY keyboard `.gct` files right to `/codes/<ID6>.gct`.
- **Bridgeless Wii-to-Wii Internet LAN Relay (Patched ARM Kernel `kernel/sock.c` + `server/`)**:
  - Play *Mario Kart: Double Dash!!*, *Kirby Air Ride*, and *1080° Avalanche* over the internet with other Nintendoesn't users **without XLink Kai or a PC bridge per player**!
  - Hosts and guests enter the same 4-letter Room Code in `[2] ONLINE` (Host uses Slot 1 `10.13.37.1`, friends use Slots 2–4), launch straight into the game, and select LAN Mode.
  - Includes a zero-dependency open-source Python 3 **Lobby & UDP Relay Server** (`server/nintendoesnt_server.py` + `Dockerfile`) that runs anywhere (home PC, VPS, Fly.io, Railway, etc.).
- **Installable Wii Home Menu Forwarder Channel (`wad/Nintendoesnt_Channel_NDNT.wad`)**:
  - Title ID **`NDNT`** (`00010001-4E444E54`), **IOS58**, and **AHBPROT (`0x03`)** enabled.
  - Pairs directly with **In-Game Exit Return Target → `NDNT CHANNEL`** so pressing `R + Z + B + D-Down` inside any GameCube game returns straight back to Nintendoesn't!
  - Also includes `nintendoesnt_forwarder.dol` for Priiloader autoboot / return-to.
- **60 FPS 3D Cover Flow + 360° Interactive Case Inspect** — Flip boxes Front ↔ Back (`A`), spin via D-Pad or Wiimote accelerometer tilt, and slide out the spinning circular GameCube Mini-Disc (`2`).
- **Per-Game Profiles, Auto Multi-Disc Grouping, Silent Fast MemCard Pre-Creation, Save Backups & GameTDB Wi-Fi Cover Downloader**.

---

## Quick Installation (Drag & Drop)

1. Download **`Nintendoesnt_SD.zip`** from the [Releases](https://github.com/AveyCole/Nintendoesnt/releases) page.
2. Extract directly onto the root of your Wii SD card:
   ```text
   sd:/apps/nintendoesnt/boot.dol        (Complete standalone Nintendoesn't + patched ARM kernel)
   sd:/apps/nintendoesnt/meta.xml
   sd:/apps/nintendoesnt/icon.png
   sd:/wad/Nintendoesnt_Channel_NDNT.wad (Optional: Wii Home Menu Channel Forwarder)
   sd:/nintendoesnt_forwarder.dol        (Optional: Priiloader Forwarder DOL)
   ```
3. Put your GameCube games in `/games/` (ISO, GCM, CISO, or FST — same layout as Nintendont).
4. Launch **Nintendoesn't** from The Homebrew Channel — or install `sd:/wad/Nintendoesnt_Channel_NDNT.wad` to your **Wii Home Menu** using **YAWM ModMii Edition** or **Wii Mod Lite** *(always make sure Priiloader / BootMii brick protection is installed before installing any custom channel WAD)*.

---

## Playing Online with Other Nintendoesn't Users

### Option A: Internet LAN Games (*Double Dash!!*, *Kirby Air Ride*, *1080° Avalanche*)
1. Run the zero-dependency relay server on any machine or cloud host with UDP `44777` & TCP `44778` open:
   ```bash
   python server/nintendoesnt_server.py --udp-port 44777 --http-port 44778
   ```
   *(Or deploy `server/Dockerfile` to any Docker host!)*
2. On each Wii in **Nintendoesn't**, press **`2`** (or click **`[2] ONLINE`**):
   - Set **Relay Server** to the server's IP/hostname.
   - Pick the same **4-Letter Room Code** (e.g., `KART`).
   - Host selects **Slot 1 (`10.13.37.1`)**; friends select **Slots 2–4** (or click the room in **Live Lobby Rooms**).
   - Click **`LAUNCH VIA RELAY`** and enter **LAN Mode** in-game!

### Option B: Direct Internet Games (*Phantasy Star Online* / *Homeland*)
- Press **`2` → `LOCAL LAN / PSO`** (or enable **BBA Emulation** in `[1] Game` / `[B] Wii Options`).
- In *PSO*, set Network Settings to **DHCP Auto** and enter your private server DNS (e.g. Schthack / Sylverant). Press **`1` → Install BBA Helper Cheat** to enable US-QWERTY USB keyboard support automatically.

---

## Controls

| Wiimote / Classic / GameCube | Action |
|---|---|
| **`Left` / `Right`** *(or Wiimote IR edge glide)* | Slide through 3D Cover Flow |
| **`Up` / `Down`** *(or click A–Z bar)* | Jump to Previous / Next Starting Letter (`# A–Z`) |
| **`A`** *(or click `[A] PLAY`)* | Launch Game *(opens Disc 1 / Disc 2 picker on 2-disc games)* |
| **`+`** *(GC `R`)* | Open **360° 3D Case Inspect** (`A` Flip 180°, `Left/Right/Tilt` Spin, `2` Slide Disc) |
| **`-`** *(GC `L`)* | Cycle Filter (`ALL` → `*FAV` → `REC` → `2-DC` → `BBA` → `SAVE`) |
| **`1`** *(GC `X`)* | **Per-Game Profile**, BBA Settings, 1-Click BBA Cheat & Save Backup |
| **`2`** *(GC `Y`)* | **Nintendoesn't Online / BBA Multiplayer Hub** |
| **`B`** | **Wii Options** (Global Settings, Download Covers, Backup All Saves) |
| **`HOME`** *(GC `Start`)* | Exit to Wii Menu / Homebrew Channel |

---

## Building from Source

- **ARM Kernel (`kernel/`):** `make -C kernel windows=1` (builds `loader/data/kernel.zip`)
- **Nintendoesn't Standalone DOL (`nintendoesnt/`):** `make -C nintendoesnt` (automatically injects `kernel.zip` via `patch_kernel.py` and builds `nintendoesnt/boot.dol`)
- **Home Menu Forwarder DOL (`forwarder/`):** `make -C forwarder`
- **Lobby & UDP Relay Server (`server/`):** `python server/nintendoesnt_server.py --self-test`

## Support
<p align="center">
  <img src="assets/cheddar-butt.jpg" width="260" alt="Gray and white cat yawning among dry oak leaves"><br>
  <em>Cheddar Butt</em>
</p>
<p align="center">
  <a href="https://ko-fi.com/aveycole">Support on Ko-fi</a> | <a href="https://buymeacoffee.com/aveycole">Buy Me a Coffee</a>
</p>
