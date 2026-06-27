# Warband Linux IME Fix

Fixes CJK and all non-ASCII IME input on the native Linux version of
Mount & Blade: Warband. Tested with Fcitx5 on GNOME/Wayland; should work
with any IME framework (ibus, Fcitx4, etc.).

## The Problem

The game's SDL_TEXTINPUT handler reads only the **first byte** of UTF-8 text.
For ASCII this works (one byte = one code point), but for multi-byte UTF-8
like Chinese `明` (E6 98 8E), only the leading byte `0xE6` is captured — a
garbage code point. The result: Chinese IME composition appears but committed
text never reaches the game's text box.

## The Fix

Two parts:

1. **Binary patch** (1 byte): Changes the game to read a full 32-bit code
   point instead of a single byte.
2. **LD_PRELOAD library**: Normalizes SDL_TEXTINPUT events to clean 32-bit
   code points before the game processes them.

The game already has a working UTF-8 encoder — it just needs valid input.

## Quick Start

### 1. Apply the binary patch

```bash
cd "/path/to/MountBlade Warband"

# Backup the original binary
cp mb_warband_linux mb_warband_linux.bak

# Apply the 1-byte patch
printf '\x8B\x44\x24\x0C\x90' | dd of=mb_warband_linux bs=1 seek=$((0xCE1F37)) conv=notrunc
```

Re-apply after game updates (Steam will overwrite the patched binary).

### 2. Download or compile the library

**Option A — Download pre-compiled** (from [Releases](../../releases)):
- Download `warband_ime_fix.so` and `warband_launch.sh`
- Place both in the game directory

**Option B — Compile yourself**:
```bash
gcc -shared -fPIC -O2 -o warband_ime_fix.so warband_ime_fix.c -ldl
chmod +x warband_launch.sh
```

### 3. Configure Steam

In Steam → Warband → Properties → Launch Options, enter:

```
"/path/to/MountBlade Warband/warband_launch.sh" %command%
```

Note: The path must be quoted if it contains spaces (e.g., "MountBlade Warband").

### 4. Launch and type

Launch the game through Steam. Open any text box (character name, save file
name) and type with your IME. Both CJK and English input should work.

## What it fixes

- ✅ Chinese/CJK IME composition and text commitment
- ✅ All BMP Unicode characters (U+0000–U+FFFF)
- ✅ English/ASCII input (preserved)
- ✅ Backspace in text boxes
- ✅ Works with Steam Linux Runtime

## Known limitations

- **Rare character skip**: Characters with low byte `0x01` (e.g., U+4E01 丁,
  about 0.4% of BMP characters) may be skipped due to a leftover KEYDOWN
  filter check. A future patch may address this.
- **Rapid IME commits**: Multiple IME commits in a single frame only register
  the last character (pre-existing game limitation).
- **Re-patch after updates**: Steam may restore the original binary during
  game updates. Re-apply the binary patch if CJK input stops working.

## Uninstall

```bash
# Restore original binary
cp mb_warband_linux.bak mb_warband_linux

# Remove Steam launch option
```

## Files

| File | Purpose |
|---|---|
| `warband_ime_fix.c` | LD_PRELOAD source code |
| `warband_ime_fix.so` | Compiled library (64-bit) |
| `warband_launch.sh` | Steam wrapper script |

## Technical details

See [TECHNICAL.md](TECHNICAL.md) for the full reverse engineering analysis.
