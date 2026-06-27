/*
 * warband_ime_fix.c — LD_PRELOAD library to fix CJK/non-ASCII IME input
 * for Mount & Blade: Warband native Linux.
 *
 * Requires binary patch applied to mb_warband_linux (see README.md):
 *   File offset 0xCE1F37: 0F BE 44 24 0C → 8B 44 24 0C 90
 *
 * Compile:
 *   gcc -shared -fPIC -O2 -o warband_ime_fix.so warband_ime_fix.c -ldl
 *
 * Usage:
 *   LD_PRELOAD=./warband_ime_fix.so ./mb_warband_linux
 *
 * For Steam, use the included warband_launch.sh wrapper script.
 */

#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>

/* SDL event constants */
#define SDL_TEXTINPUT             0x303
#define SDL_TEXTINPUTEVENT_TEXT_SIZE 32

/* SDL_TextInputEvent layout */
typedef struct {
	uint32_t type;                             /* offset 0x00 */
	uint32_t timestamp;                        /* offset 0x04 */
	uint32_t windowID;                         /* offset 0x08 */
	char     text[SDL_TEXTINPUTEVENT_TEXT_SIZE];/* offset 0x0C */
} SDL_TextInputEvent;

/* SDL_Event — 56 bytes on x86_64 */
typedef union {
	uint32_t          type;
	SDL_TextInputEvent text;
	uint8_t           padding[56];
} SDL_Event;

typedef int (*SDL_PollEvent_t)(SDL_Event *event);
static SDL_PollEvent_t real_SDL_PollEvent;

/*
 * Decode a UTF-8 byte sequence to a Unicode code point.
 * Handles 1-4 byte sequences. Returns U+FFFD for invalid sequences.
 */
static uint32_t utf8_decode(const char *restrict s, int *restrict consumed)
{
	const unsigned char c0 = (unsigned char)s[0];

	if (c0 < 0x80) {
		*consumed = 1;
		return (uint32_t)c0;
	}

	if ((c0 & 0xE0) == 0xC0) {
		const unsigned char c1 = (unsigned char)s[1];
		if ((c1 & 0xC0) != 0x80) goto invalid;
		*consumed = 2;
		return ((uint32_t)(c0 & 0x1F) << 6) |
		       ((uint32_t)(c1 & 0x3F));
	}

	if ((c0 & 0xF0) == 0xE0) {
		const unsigned char c1 = (unsigned char)s[1];
		const unsigned char c2 = (unsigned char)s[2];
		if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80)
			goto invalid;
		*consumed = 3;
		return ((uint32_t)(c0 & 0x0F) << 12) |
		       ((uint32_t)(c1 & 0x3F) << 6)  |
		       ((uint32_t)(c2 & 0x3F));
	}

	if ((c0 & 0xF8) == 0xF0) {
		const unsigned char c1 = (unsigned char)s[1];
		const unsigned char c2 = (unsigned char)s[2];
		const unsigned char c3 = (unsigned char)s[3];
		if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80 ||
		    (c3 & 0xC0) != 0x80)
			goto invalid;
		*consumed = 4;
		return ((uint32_t)(c0 & 0x07) << 18) |
		       ((uint32_t)(c1 & 0x3F) << 12) |
		       ((uint32_t)(c2 & 0x3F) << 6)  |
		       ((uint32_t)(c3 & 0x3F));
	}

invalid:
	*consumed = 1;
	return 0xFFFDu; /* Unicode replacement character */
}

/*
 * Interposed SDL_PollEvent.
 *
 * For every SDL_TEXTINPUT event, decodes the UTF-8 text to a Unicode
 * code point and writes it as a clean 32-bit little-endian value into
 * event->text.text[0..3].
 *
 * Why this is needed even for ASCII:
 * The binary patch at 0x10e1f37 changed movsbl→movl, so the game now
 * reads 4 bytes from text[0..3]. For ASCII events like "a", SDL only
 * sets text[0]='a' and text[1]='\0' — bytes 2-3 contain uninitialized
 * stack garbage. We must write a clean 32-bit code point for ALL events.
 */
int SDL_PollEvent(SDL_Event *event)
{
	if (__builtin_expect(!real_SDL_PollEvent, 0)) {
		real_SDL_PollEvent = (SDL_PollEvent_t)dlsym(RTLD_NEXT,
			"SDL_PollEvent");
		if (!real_SDL_PollEvent)
			return 0;
	}

	const int ret = real_SDL_PollEvent(event);

	if (ret == 0 || event->type != SDL_TEXTINPUT)
		return ret;

	/* Decode UTF-8 to Unicode code point */
	int consumed;
	uint32_t cp = utf8_decode(event->text.text, &consumed);

	/* Write clean 32-bit little-endian code point into text[0..3] */
	uint32_t *dst = (uint32_t *)event->text.text;
	*dst = cp;

	/* Null-terminate for safety */
	event->text.text[4] = '\0';

	return ret;
}
