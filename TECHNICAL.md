# Technical Analysis: Warband Linux IME Bug

## Root Cause

The bug is a single instruction at `0x10e1f37` in `CD3DApplication::Run()`:

```asm
; SDL_TEXTINPUT handler — reads the committed text from IME
10e1f37: movsbl 0xc(%rsp), %eax    ; Read ONLY text[0] — 1 byte, sign-extended
10e1f3c: cmp    $0x1, %al          ; KEYDOWN state filter (state=1 → skip)
10e1f3e: je     10e1e88
10e1f44: mov    %eax, last_key_pressed  ; Store as "key code"
```

`movsbl` (move sign-extend byte to long) reads a single byte from
`SDL_TextInputEvent.text[0]` and sign-extends it to 32 bits.

For the Chinese character `明` (UTF-8: `E6 98 8E`):
- `text[0]` = `0xE6`
- Sign-extended to `0xFFFFFFE6`
- `0xFFFFFFE6` is not a valid Unicode code point (max is U+10FFFF)
- The game's UTF-8 encoder produces garbage output

For ASCII `a`:
- `text[0]` = `0x61`
- Sign-extended to `0x00000061`
- This happens to equal the correct code point for `a` (U+0061)
- Works by coincidence

## The Hidden UTF-8 Encoder

The game's text box class (`rglText_box`) contains a working UTF-8 encoder
at `0xdd9330`:

```c
// Pseudocode of the encoder at 0xdd9330
void codepoint_to_utf8(uint32_t cp, char *out1, char *out2, char *out3,
                        int *count) {
    if (cp <= 0x7F) {
        *out1 = cp;                    *count = 1;
    } else if (cp <= 0x7FE) {
        *out1 = (cp >> 6)  | 0xC0;
        *out2 = (cp & 0x3F) | 0x80;    *count = 2;
    } else {
        *out1 = (cp >> 12) | 0xE0;
        *out2 = ((cp >> 6) & 0x3F) | 0x80;
        *out3 = (cp & 0x3F) | 0x80;    *count = 3;
    }
}
```

The encoder handles Unicode BMP code points (U+0000–U+FFFF) producing 1-3
byte UTF-8 output. Each byte is then appended to the text string via
`rglString::append(char)`.

This means: **if we feed a valid Unicode code point into `last_key_pressed`,
the game will correctly encode and display CJK text.**

## Full Event Flow

```
IME (Fcitx5/ibus)
  ↓ sends committed text via X11/Wayland
SDL2
  ↓ generates SDL_TEXTINPUT event with full UTF-8 text
SDL_PollEvent()
  ↓
[our LD_PRELOAD]: decode UTF-8 → clean 32-bit code point in text[0..3]
  ↓
CD3DApplication::Run() [0x10e1f37]
  ↓ movl 0xc(%rsp), %eax   ← patched from movsbl
  ↓
last_key_pressed (0x44de300)
  ↓ Application::FrameMove() [0xf3610d]
  ↓
rgl_window_manager+0x4eac (0x20b508c)
  ↓ rglWindow_manager::tick()
  ↓
rglText_box::handle_event() [0xddfe20]
  ↓ reads code point from rgl_window_manager+0x4eac
  ↓
codepoint_to_utf8() [0xdd9330]
  ↓ converts code point → 1-3 byte UTF-8
  ↓
rglString::append(char) [0xdebf70]
  ↓ appends each byte to display string
  ↓
Character displayed ✓
```

## Event Dispatch Table

`CD3DApplication::Run()` at `0x10e1e50` handles these SDL events:

| Event type | Value | Handler | Notes |
|---|---|---|---|
| `SDL_QUIT` | 0x100 | Sets quit flag | — |
| `SDL_MOUSEMOTION` | 0x200 | Process mouse state | — |
| `SDL_KEYDOWN` | 0x300 | Backspace only | Non-backspace keys use `SDL_GetKeyboardState` |
| `SDL_TEXTINPUT` | 0x303 | **BUG** — only text[0] | Patched to read 32-bit code point |
| `SDL_TEXTEDITING` | 0x302 | **Not handled** | Falls through ignored |
| `SDL_MOUSEWHEEL` | 0x403 | Scroll input | — |
| Everything else | — | Ignored | — |

## Why the Binary Patch Alone Isn't Enough

The patch changes `movsbl` to `movl`:

```diff
- 0F BE 44 24 0C    movsbl 0xc(%rsp), %eax   ; read 1 byte
+ 8B 44 24 0C       movl   0xc(%rsp), %eax   ; read 4 bytes
+ 90                nop
```

This makes the game read all 4 bytes from `text[0..3]` as a 32-bit integer.
But SDL2's TEXTINPUT events only guarantee the UTF-8 string is null-terminated
— bytes beyond the terminator contain **uninitialized stack memory**.

For ASCII `"a"`:
```
text[0..5] = [61 00 XX XX XX XX]
                      ^^^^^^ garbage
movl reads: 0xXXXX0061  ← contaminated code point
```

The LD_PRELOAD library fixes this by always writing a clean 32-bit
little-endian code point for every TEXTINPUT event.

## The `cmp $0x1, %al` Filter

After the `movl`, the handler still has:

```asm
cmp $0x1, %al    ; check low byte of code point
je  skip          ; skip if == 1
```

This filter exists because the same code path handles `SDL_KEYDOWN` events,
where offset `0x0C` is `event.key.state` (Uint8). `state=1` means
`SDL_PRESSED`, which should be skipped (the game uses `SDL_GetKeyboardState`
for gameplay keys, not text input).

For `SDL_TEXTINPUT`, `offset 0x0C` is `text[0..3]`. A Unicode code point
like U+4E01 (丁) has low byte `0x01` and would be incorrectly skipped. This
affects about 0.4% of BMP characters. The filter can be patched out with an
additional 2-byte change if needed.

## Steam Runtime Workaround

Steam's Linux Runtime (pressure-vessel) strips `LD_PRELOAD` from the
environment before launching the game. The workaround is a wrapper script
(`warband_launch.sh`) that re-injects `LD_PRELOAD` before exec-ing the game.

Additionally, `LD_PRELOAD` uses **both** spaces and colons as separators, so
paths containing spaces (e.g., "MountBlade Warband") are interpreted as
multiple paths. The wrapper copies the `.so` to `/tmp` to avoid this.

## Key Addresses

| Symbol | Address | Notes |
|---|---|---|
| `last_key_pressed` | `0x44de300` | Global variable, in .bss |
| `rgl_window_manager+0x4eac` | `0x20b508c` | Key code field |
| Binary base | `0x400000` | Non-PIE (ELF EXEC) |
| Patch location | vaddr `0x10e1f37` | File offset `0xCE1F37` |
| UTF-8 encoder | `0xdd9330` | `codepoint_to_utf8()` |
| Text box handler | `0xddfe20` | `rglText_box::handle_event()` |
| String append | `0xdebf70` | `rglString::append(char)` |

The binary is non-PIE (ELF type `EXEC`), so all addresses are absolute at
runtime — no ASLR offset calculation needed.

## Environment

- Game version: 1.174 (2018 engine update)
- Binary: ELF 64-bit x86-64, dynamically linked, stripped
- SDL2: System `libSDL2-2.0.so.0` (not bundled)
- RPATH: Build machine paths (not valid at runtime) — needs `LD_LIBRARY_PATH`
  for bundled libs when launched outside Steam
- Bundled libraries: `libGLEW.so.2.1`, `libfmodex64.so`, `libsteam_api.so`

## Investigation Method

1. `objdump -d` to disassemble the binary
2. Located `SDL_PollEvent` PLT entry at `0x9dd3a0`
3. Found all call sites — exactly 2, both in `CD3DApplication::Run()`
4. Traced event dispatch logic — identified the `movsbl` at `0x10e1f37`
5. Found UTF-8 encoder at `0xdd9330` — confirmed it's a proper codec
6. LD_PRELOAD instrumentation confirmed SDL_TEXTINPUT events arrive
7. Binary patch + LD_PRELOAD normalization fixes the pipeline
