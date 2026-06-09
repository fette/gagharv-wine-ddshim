# 英雄伝説V 海の檻歌 — Wine Setup Guide (macOS → AYN Thor)

Game: 英雄伝説V 海の檻歌 (Eiyuu Densetsu V: Umi no Oriuta)  
Developer: Nihon Falcom, 1999. This copy: 2007 XP/Vista repack (digital distribution).  
Tool: Sikarugir Creator 1.0.11 (install via `brew install --cask sikarugir`)  
Game files (source): `~/Library/Mobile Documents/com~apple~CloudDocs/Procured Games/ED5/`  
Game files (local copy): `~/Games/ED5/`

---

## What this version is

- **No CD check** — all data (ED5_DT00–10.DAT) is pre-extracted, no disc needed
- **No SecuROM / SafeDisc** — no copy protection to work around
- **Music stored as files** — `WAVEDVD/` (WAV) and `MIDI_GM/` (MIDI), not CD audio
- **BGM set to WAVE** — confirmed via Ed5_cfg.exe
- **One registry key** — `HKCU\Software\Falcom\ED5_XP` → `InstDir` (REG_SZ)
- **Save folder** — auto-created at `C:\users\<name>\ED5_XP\` on first launch

---

## macOS — Working configuration (June 2026)

**Status: confirmed working.** Engine: `WS12WineCX24.0.7_7` via Sikarugir.  
Wrapper: `~/Applications/Sikarugir/ED5-CX24.app`

All WS12 engines use experimental WOW64, which breaks the game's hiragana rendering.
The fix is ddshim (see below) — it patches the rendering at runtime. No engine change needed.

### Setup steps

**1 — Copy game files out of iCloud**

Wine must not run against iCloud-backed paths (latency and attribute writes cause crashes).

```bash
cp -r ~/Library/Mobile\ Documents/com\~apple\~CloudDocs/Procured\ Games/ED5 ~/Games/ED5
```

**2 — Create wrapper**

Open Sikarugir Creator → download `WS12WineCX24.0.7_7` engine → Create New Blank Wrapper,
name it `ED5-CX24`.

**3 — Configure**

Open Configure.app (right-click wrapper → Show Package Contents):

- **Configuration tab → Install Software → Copy a Folder Inside**: point at `~/Games/ED5/ED5_XP/`.
  Lands at `C:\Program Files\ED5_XP\`.
- **Configuration tab → Windows app**: `C:\Program Files\ED5_XP\Ed5_xp.exe`
- **Configuration tab → Unix Commands**: `export LANG=ja_JP.UTF-8`
  (critical for Shift-JIS — without it menus show as mojibake)
- **Configuration tab**: leave D3DMetal, DXMT, DXVK unchecked (DirectDraw game, WineD3D is correct)
- **Tools tab → Config Utility (winecfg) → アプリケーション tab**: Windows version → Windows XP
- **Tools tab → Config Utility (winecfg) → ライブラリ tab**: add `ddraw` → set to Native (ネイティブ)
- **Winetricks**: install `cjkfonts` and `fakejapanese`

**4 — Add registry key**

Tools tab → Registry Editor → navigate to `HKEY_CURRENT_USER\Software\`, create:

```
[HKEY_CURRENT_USER\Software\Falcom\ED5_XP]
"InstDir" = "C:\Program Files\ED5_XP\"   (REG_SZ)
```

**5 — Install ddshim + cnc-ddraw**

See the ddshim section below. The game folder needs:
- `ddraw.dll` — ddshim (the text fix + cnc-ddraw forwarder)
- `cncdraw.dll` — cnc-ddraw (renamed; handles windowed mode)
- `ddraw.ini` — cnc-ddraw config

```bash
# From the gdifix build directory:
cp /Users/fet/gdifix/ddshim.dll \
  ~/Applications/Sikarugir/ED5-CX24.app/Contents/SharedSupport/prefix/drive_c/Program\ Files/ED5_XP/ddraw.dll
```

`cncdraw.dll` and `ddraw.ini` should already be in place in the working wrapper.

**6 — Launch**

Test Run → game opens in a 640×480 window. Check `C:\gdifix.log` if something goes wrong.

### Audio note

BGM is set to WAVE via Ed5_cfg.exe. To reopen it: temporarily set Windows app to
`C:\Program Files\ED5_XP\Ed5_cfg.exe`, run, restore to `Ed5_xp.exe`.

---

## The text fix: ddshim.dll

### Root cause

Wine experimental WOW64 (all WS12 engines, Wine 9+) runs 32-bit Windows apps in a
32-bit process, but GDI calls are handled by a 64-bit GDI host in a separate address
space. When a 32-bit app calls `CreateDIBSection`, the returned `pvBits` pointer points
into the 32-bit process. But when the app subsequently calls `TextOutA` to render into
that DIBSection, the 64-bit host renders into its own 64-bit buffer and **never copies
the pixels back** to the 32-bit `pvBits`. The 32-bit app sees only zeros.

This game (Ed5_xp.exe) has two text rendering paths:

**All text uses the pvBits glyph cache path:**  
At startup, the game calls `TextOutA` ~165+ times into a 32×32 1bpp DIBSection — one
call per character: all basic and voiced hiragana, all katakana (including small forms),
punctuation, and any kanji needed for the current scene. After each call the game reads
`pvBits` directly to extract the 1bpp bitmap and stores it in an internal glyph cache.
In-game text is then rendered entirely from that cache.

Under WOW64, `pvBits` stays zeroed → cache empty → all text invisible.

**`GetGlyphOutlineW` works correctly in WOW64** (unlike `TextOutA`) because GGO writes
glyph data into a caller-provided buffer in the 32-bit address space, rather than going
through the pvBits sync path. This is the key that makes ddshim possible.

**A previous theory** held that only 40 hiragana went through pvBits (the rest via
DC→BitBlt). That was wrong — instrumentation shows all ~165+ startup characters plus
scene-specific kanji all going through the same pvBits cache path.

**A previous theory** also held that the bug was a 16-byte row alignment issue in
GGO_BITMAP output. Also wrong — the game never calls GGO at all (confirmed via
`GetProcAddress` hook: the game only GPA's `"IsProcessorFeaturePresent"`, nothing else).
The alignment fix code is still present in ddshim.c but is a no-op in practice.

### How ddshim works

ddshim lives in the game folder as `ddraw.dll`. Wine's "native" ddraw override picks it
up first. It:

1. Forwards all DirectDraw calls to `cncdraw.dll` (cnc-ddraw, renamed) via JMP trampolines
2. Hooks `CreateDIBSection`, `TextOutA`, `BitBlt`, and `GetProcAddress` in the game's IAT
   at load time via VirtualProtect patching
3. Tracks all DIBSections created by the game
4. When `TextOutA` is called on a DC whose bitmap is a tracked DIBSection:
   - Zeroes `pvBits` — this prevents Wine's write-back (Wine only syncs back when it
     sees a non-zero background; with zeros it renders into its own buffer and ignores pvBits)
   - Calls `GetGlyphOutlineW` to get the correct 1bpp glyph bitmap
   - Computes `row_off = baseline_y − gm.gmptGlyphOrigin.y` — the number of empty rows
     before the glyph starts in the cell (0 for full-height kana, up to 11 for 。、ー)
   - Copies GGO data into `pvBits` at `row_off`, placing the glyph at its correct vertical
     position in the 32×32 cell
   - If `pvBits[0..3]` is still zero after the copy (row 0 is blank because `row_off > 0`
     or the glyph's top row is empty), sets a sentinel bit at `pvBits[3] bit 0` — the
     top-right corner pixel, which is unused margin for all observed characters
   - Returns `TRUE` without calling Wine's `TextOutA` — suppresses the DC render entirely,
     which eliminated a shadow/double-render artifact seen in earlier builds

The game reads the filled `pvBits` immediately after `TextOutA` returns and caches the
glyph. The check `pvBits[0..3] != 0` must pass or the game treats the glyph as uncached
and skips it — the sentinel satisfies this for glyphs with empty top rows.

### Files

| File | Location |
|---|---|
| `ddshim.c` | `/Users/fet/gdifix/ddshim.c` |
| `ddraw.dll` (ddshim) | `C:\Program Files\ED5_XP\ddraw.dll` in the wrapper |
| `cncdraw.dll` (cnc-ddraw) | `C:\Program Files\ED5_XP\cncdraw.dll` in the wrapper |
| `ddraw.ini` | `C:\Program Files\ED5_XP\ddraw.ini` — cnc-ddraw config |
| `gdifix.log` | `C:\gdifix.log` — runtime log, check after each run |

**Build command:**
```bash
cd /Users/fet/gdifix
i686-w64-mingw32-gcc -shared -Wl,--kill-at -o ddshim.dll ddshim.c -mwindows
```

**Deploy to macOS wrapper:**
```bash
cp /Users/fet/gdifix/ddshim.dll \
  ~/Applications/Sikarugir/ED5-CX24.app/Contents/SharedSupport/prefix/drive_c/Program\ Files/ED5_XP/ddraw.dll
```

**ddraw.ini** (cnc-ddraw config — already present in working wrapper):
```ini
width=640
height=480
windowed=true
fullscreen=false
renderer=opengl
nonexclusive=true
singlecpu=false
fake_mode=640x480x16
anti_aliased_fonts_min_size=9999
```

---

## AYN Thor — Setup (Winlator)

The Thor runs Wine on Android ARM via Box64. Recommended app: **Winlator** (per-container
Wine version selection is the main diagnostic lever).

The same WOW64 text bug likely applies with Wine 9+ containers. ddshim is the fix and the
same compiled binary works — it's a plain 32-bit Windows DLL.

### Step 1 — Transfer game files

Copy `ED5_XP/` to the Thor. Options:
- USB/MTP to internal storage: e.g. `/sdcard/Games/ED5_XP/`
- microSD card

Don't keep files inside the Winlator APK storage — use external storage or copy into the
container's C: drive via Winlator's file manager for easy access.

### Step 2 — Transfer ddshim files

Copy these three files to the Thor alongside the game folder (e.g. `/sdcard/Games/`):
- `ddraw.dll` — from `/Users/fet/gdifix/ddshim.dll` (rename on transfer, or copy as-is
  and rename on device)
- `cncdraw.dll` — from the macOS wrapper:
  `~/Applications/Sikarugir/ED5-CX24.app/Contents/SharedSupport/prefix/drive_c/Program Files/ED5_XP/cncdraw.dll`
- `ddraw.ini` — from the same location

### Step 3 — Create a Winlator container

In Winlator: **+** → new container. Settings:
- Wine version: **default** to start (adjust if needed — see troubleshooting below)
- Screen size: 640×480 or match the Thor display
- D3D translation: **none** (DirectDraw game — DXVK/VKD3D not wanted)

### Step 4 — Place game files

In Winlator's file manager, copy `ED5_XP/` into the container at `C:\Program Files\`.

Then copy `ddraw.dll`, `cncdraw.dll`, and `ddraw.ini` into `C:\Program Files\ED5_XP\`.

### Step 5 — Set Japanese locale

In container settings → Environment Variables:
```
LANG=ja_JP.UTF-8
```

### Step 6 — Set Windows version to XP

In container settings or via winecfg inside the container → Applications tab →
Windows version: **Windows XP**.

### Step 7 — Install Japanese fonts

**If winetricks is available:**
```
winetricks fakejapanese_ipamona
```
Installs IPAMonaGothic registered as ＭＳ ゴシック.

**If winetricks is not available:**
1. Get `ipag.ttf` (IPAGothic) onto the device
2. Copy into `C:\Windows\Fonts\` inside the container
3. Add registry entry:
   ```
   [HKEY_LOCAL_MACHINE\Software\Microsoft\Windows NT\CurrentVersion\Fonts]
   "IPA Gothic (TrueType)"="ipag.ttf"
   ```

### Step 8 — Add the registry key

In the container's registry editor:
```
[HKEY_CURRENT_USER\Software\Falcom\ED5_XP]
"InstDir"="C:\Program Files\ED5_XP\"    (REG_SZ)
```

### Step 9 — Set ddraw override

In winecfg → Libraries tab: add `ddraw` → set to **Native**.

This tells Wine to load our `ddraw.dll` (ddshim) from the game folder instead of its
built-in DirectDraw.

### Step 10 — Launch and check

Run `Ed5_xp.exe`. Check:

| What you see | Meaning | Next step |
|---|---|---|
| Game runs, text visible | Everything working | Done |
| Game runs, text blank | WOW64 bug, ddshim not loading | Check ddraw override; verify `ddraw.dll` and `cncdraw.dll` are in the game folder |
| Game exits immediately | ChangeDisplaySettings blocked, or missing files | Check `gdifix.log`; check `cncdraw.dll` and `ddraw.ini` present; check registry key |
| Mojibake in menus | `LANG` not set | Verify `LANG=ja_JP.UTF-8` in container env vars |

### Troubleshooting — text still blank after ddshim

If ddshim is loaded (check `gdifix.log` — you should see 100+ `TextOutA` entries with
`nz>0`) but text is still invisible, the Wine version may have a different rendering path.
Try switching the container Wine version to 7.x or earlier, which predate WOW64 and run
32-bit apps natively. With an older Wine, ddshim is still harmless and cnc-ddraw still
handles windowed mode.

### Troubleshooting — cnc-ddraw causing display issues

If the game runs but the display looks wrong (tearing, wrong resolution, blank screen),
cnc-ddraw may not be playing well with Winlator's display layer. Try editing `ddraw.ini`:
- `renderer=gdi` instead of `opengl`
- `windowed=false` to let the game go fullscreen natively

If cnc-ddraw is the problem entirely, it can be removed from the equation: ddshim needs
`cncdraw.dll` to load, so both files must stay. The alternative is to strip the cnc-ddraw
forwarding from ddshim and compile a version that passes DirectDraw calls straight to
Wine's built-in — this would be a small source change in the `DECL_FWD` / `resolve_forward`
section of `ddshim.c`.

---

## Diagnostics

| Symptom | Likely cause | Fix |
|---|---|---|
| Mojibake (???) in menus | `LANG` not set | Set `LANG=ja_JP.UTF-8` |
| Game exits immediately, no window | cnc-ddraw not loading, or registry key missing | Check `gdifix.log`; verify `cncdraw.dll` and `ddraw.ini` in game folder; check `InstDir` registry key |
| Blank text everywhere | ddshim not loading or WOW64 mismatch | Verify `ddraw` override is Native; check `gdifix.log` for 40 TextOutA entries |
| No music | BGM mode wrong | Run Ed5_cfg.exe, confirm WAVE selected |
| `gdifix.log` absent | ddshim not loading at all | ddraw override not set, or `ddraw.dll` not in game folder |

---

## File reference

| File | Purpose |
|---|---|
| `ED5_XP/Ed5_xp.exe` | Main game executable |
| `ED5_XP/Ed5_cfg.exe` | Config tool — audio (MIDI/WAV), VRAM, DirectInput |
| `ED5_XP/ddraw.dll` | ddshim — text fix + cnc-ddraw forwarder |
| `ED5_XP/cncdraw.dll` | cnc-ddraw — DirectDraw wrapper, windowed mode |
| `ED5_XP/ddraw.ini` | cnc-ddraw config |
| `ED5_XP/ED5_DT*.DAT` | All game data |
| `ED5_XP/MIDI_GM/` | MIDI music tracks |
| `ED5_XP/WAVEDVD/` | WAV music tracks (in use) |
| `FALCOM.INF` | Falcom installer script |
| `SaveFolderUtility/SaveFolderUtility.exe` | Moves save data location |
| `海の檻歌マニュアル.pdf` | Game manual (Japanese) |
| `/Users/fet/gdifix/ddshim.c` | ddshim source |
