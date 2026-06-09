# gagharv-wine-ddshim

A fix for blank text in the Falcom Gagharv trilogy under modern Wine.

**Confirmed working:** 英雄伝説V 海の檻歌 (Eiyuu Densetsu V: Umi no Oriuta, 2007 XP repack)  
**Likely applies to:** 英雄伝説III 白き魔女 and 英雄伝説IV 朱紅い雫 (same engine generation)

---

## The problem

All in-game text is invisible on Wine 9+ (including all CrossOver WS12 engines). Every
character — hiragana, katakana, kanji, punctuation — appears as blank space.

**Root cause:** Wine's experimental WOW64 mode routes GDI calls through a 64-bit host
process. When the game calls `TextOutA` to render into a `CreateDIBSection` buffer, the
host renders into its own address space and never syncs pixels back to the 32-bit `pvBits`
pointer. The game reads `pvBits` directly to build a glyph cache at startup — finds zeros
— and all text is invisible for the entire session.

## The fix

**ddshim** (`ddraw.dll` in this repo) is a shim DLL that intercepts `TextOutA` and uses
`GetGlyphOutlineW` instead — which writes into a caller-provided 32-bit buffer and is
unaffected by the WOW64 sync issue. It copies the correct glyph bitmaps into `pvBits` at
the right vertical position and returns without calling the real `TextOutA`. The game's
glyph cache fills correctly and all text renders.

ddshim also forwards DirectDraw calls to cnc-ddraw (`cncdraw.dll`) for windowed mode
support.

## What you need

From this repo:
- `ddraw.dll` — ddshim (prebuilt)
- `cncdraw.dll` — cnc-ddraw, renamed
- `ddraw.ini` — cnc-ddraw config

Place all three in the game folder (`C:\Program Files\ED5_XP\` or equivalent).
Then set the `ddraw` Wine library override to **Native** in winecfg.

---

## macOS setup (Sikarugir / CrossOver)

**Status: confirmed working.** Engine: `WS12WineCX24.0.7_7` via Sikarugir.

### Setup steps

**1 — Get game files onto a local path**

Wine must not run against iCloud-backed or network paths (latency and attribute writes
cause crashes). Copy the game folder to somewhere local first, e.g. `~/Games/ED5/`.

**2 — Create wrapper**

Open Sikarugir Creator → download `WS12WineCX24.0.7_7` engine → Create New Blank Wrapper.

**3 — Configure**

Open Configure.app (right-click wrapper → Show Package Contents):

- **Configuration tab → Install Software → Copy a Folder Inside**: point at your local `ED5_XP/`.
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

Copy `ddraw.dll`, `cncdraw.dll`, and `ddraw.ini` from this repo into the game folder
inside your wrapper:

```bash
cp ddraw.dll cncdraw.dll ddraw.ini \
  ~/Applications/Sikarugir/<YourWrapper>.app/Contents/SharedSupport/prefix/drive_c/Program\ Files/ED5_XP/
```

**6 — Launch**

Test Run → game opens in a 640×480 window. Check `C:\gdifix.log` if something goes wrong.

### Audio note

BGM is set to WAVE via Ed5_cfg.exe. To reopen it: temporarily set Windows app to
`C:\Program Files\ED5_XP\Ed5_cfg.exe`, run, restore to `Ed5_xp.exe`.

---

## AYN Thor setup (Winlator)

The Thor runs Wine on Android ARM via Box64. Recommended app: **Winlator** (per-container
Wine version selection is the main diagnostic lever).

The same WOW64 text bug applies with Wine 9+ containers. ddshim is the fix and the same
compiled binary works — it's a plain 32-bit Windows DLL.

### Step 1 — Transfer game files

Copy `ED5_XP/` to the Thor. Options:
- USB/MTP to internal storage: e.g. `/sdcard/Games/ED5_XP/`
- microSD card

Don't keep files inside the Winlator APK storage — use external storage or copy into the
container's C: drive via Winlator's file manager for easy access.

### Step 2 — Transfer ddshim files

Copy `ddraw.dll`, `cncdraw.dll`, and `ddraw.ini` from this repo to the Thor alongside the
game folder (e.g. `/sdcard/Games/`).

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
| Blank text everywhere | ddshim not loading or WOW64 mismatch | Verify `ddraw` override is Native; check `gdifix.log` for 100+ TextOutA entries |
| No music | BGM mode wrong | Run Ed5_cfg.exe, confirm WAVE selected |
| `gdifix.log` absent | ddshim not loading at all | ddraw override not set, or `ddraw.dll` not in game folder |

---

## How ddshim works (technical)

ddshim lives in the game folder as `ddraw.dll`. Wine's "native" ddraw override picks it
up first. It:

1. Forwards all DirectDraw calls to `cncdraw.dll` (cnc-ddraw, renamed) via JMP trampolines
2. Hooks `CreateDIBSection`, `TextOutA`, `BitBlt`, and `GetProcAddress` in the game's IAT
   at load time via `VirtualProtect` patching
3. Tracks all DIBSections created by the game
4. When `TextOutA` is called on a DC whose bitmap is a tracked DIBSection:
   - Zeroes `pvBits` — prevents Wine's write-back (Wine only syncs back when pvBits is
     non-zero; zeroing it first causes Wine to render into its own buffer and leave pvBits alone)
   - Calls `GetGlyphOutlineW` to get the correct 1bpp glyph bitmap into a 32-bit buffer
   - Computes `row_off = baseline_y − gm.gmptGlyphOrigin.y` — the number of empty rows
     before the glyph starts in the cell (0 for full-height kana, up to 11 for 。、ー)
   - Copies GGO data into `pvBits` at `row_off`, placing the glyph at its correct vertical
     position in the 32×32 cell
   - If `pvBits[0..3]` is still zero after the copy (row 0 is blank because `row_off > 0`
     or the glyph's top row is naturally empty), sets a sentinel bit at `pvBits[3] bit 0`
     so the game's cache validity check passes
   - Returns `TRUE` without calling Wine's `TextOutA` — suppresses the DC render entirely,
     eliminating a shadow/double-render artifact

The game caches ~165+ characters at startup (all hiragana, katakana, small kana,
punctuation) plus scene-specific kanji on demand, all via this pvBits path.

### Building from source

Requires a MinGW cross-compiler targeting i686:

```bash
i686-w64-mingw32-gcc -shared -Wl,--kill-at -o ddraw.dll ddshim.c -mwindows
```

### About the 2007 XP repack

- **No CD check** — all data (ED5_DT00–10.DAT) is pre-extracted, no disc needed
- **No SecuROM / SafeDisc** — no copy protection to work around
- **Music stored as files** — `WAVEDVD/` (WAV) and `MIDI_GM/` (MIDI), not CD audio
- **BGM set to WAVE** — confirmed via Ed5_cfg.exe
- **One registry key** — `HKCU\Software\Falcom\ED5_XP` → `InstDir` (REG_SZ)
- **Save folder** — auto-created at `C:\users\<name>\ED5_XP\` on first launch
