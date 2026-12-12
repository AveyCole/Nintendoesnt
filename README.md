# Nintendoesn't

[Support on Ko-fi](https://ko-fi.com/aveycole) | [Buy Me a Coffee](https://buymeacoffee.com/aveycole)

**A GameCube IPL BIOS-styled 60 FPS 3D Orbit Ring & Cover Flow, Built-In Gecko Cheat Manager, Online BBA Multiplayer, Per-Game Profile & 4:3 CRT-tuned fork of [FIX94/Nintendont](https://github.com/FIX94/Nintendont).**

> *"Does what Nintendont doesn't."*

**Nintendoesn't v4.1** is a **100% standalone, single-`boot.dol` drop-in replacement** for Nintendont — no separate `/apps/Nintendont/` installation needed! It embeds the official FIX94 Nintendont core directly inside `boot.dol` with a **GameCube IPL BIOS cosmic indigo visual interface**, **built-in Gecko/Ocarina Cheat Manager & Wi-Fi Downloader**, **Online BBA Multiplayer Hub**, and an installable **Wii Home Menu Forwarder Channel (`NDNT`)**.

---

## What's New in Nintendoesn't v4.2

- **Native USB Controller Support (Menu + In-Game, Built with Legacy `devkitARM r53-1`)**:
  - **PS5 DualSense & DualSense Edge** (`054C:0CE6` / `0DF2`) — Built directly into the kernel and menu UI (no external `.ini` required).
  - **Nintendo Switch Pro** (`057E:2009`) — Native USB handshake, 12-bit packed stick decoding, Player 1 LED, and rumble.
  - **Nintendo Switch 2 Pro** (`057E:2069`) — Split-interface `/dev/usb/ven` bulk init + HID report parser.
  - **Xbox One / Series X\|S** (`045E:*`) — Native `/dev/usb/ven` Microsoft GIP driver with 10-bit analog triggers + digital click, 16-bit sticks, and rumble.
- **On-Device USB Controller Mapper & Live Packet Monitor (`[B]` Options → `USB CONTROLLER MAPPER`)**:
  - Live `VID:PID` & 16-byte raw hex packet readout + 18-step guided remap wizard that writes standard `/controllers/<VID>_<PID>.ini` directly on your Wii (with `Power=0,00` so the standard **`R + Z + B + D-Down`** exit combo always works cleanly).
- **Configurable Controller Order (`[B]` Options → `CONTROLLER ORDER (USB / GC)`)**:
  - Set **`USB / BT AS P1`** to use your USB controller as **Player 1** even when physical GameCube controllers are plugged in (`GC P1, USB P2` / `GC P1-2, USB P3` / `AUTO (GC FIRST)` also supported).
- **Built-In Gecko / Ocarina Cheat Manager (`[1]` Game Profile → `MANAGE / DOWNLOAD CHEATS`)**:
  - **1-Click Wi-Fi Cheat Downloader** — Fetches standard Gecko `.txt` cheat lists directly on the Wii (`https://codes.rc24.xyz/txt.php?txt=<ID6>`) and saves them to `/txtcodes/<ID6>.txt`.
  - **Interactive Cheat Toggle List** — Enable or disable individual codes with full **D-Pad, GameCube Analog Stick, and Wiimote IR** navigation (including selectable bottom action buttons: `DOWNLOAD WI-FI`, `APPLY & SAVE .GCT`, `DISABLE ALL`).
  - **Automatic `.gct` Compiler** — Compiles selected codes straight to `/codes/<ID6>.gct`, remembers your selections per game, and automatically enables Ocarina cheats when launching.
- **GameCube IPL BIOS Visual Design (`v4.0+`)** — Deep cosmic indigo void, animated perspective floor grid, spinning 3D translucent GameCube with glowing lavender inner core, default **3D Orbital Ring** view around the cube, and toggleable **IPL Cover Flow** (`-` / GC `L`).
- **Full D-Pad & GameCube Analog Stick Navigation** — Smooth edge-trigger + hold-repeat across every menu, modal, cheat list, and action button bar.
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
| **`-`** *(GC `L`)* | Toggle View Mode (**IPL Ring** ↔ **IPL Cover Flow**) |
| **`1`** *(GC `X`)* | **Per-Game Profile**, **Gecko Cheat Manager**, BBA Settings & Save Backup |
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
