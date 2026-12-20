/* OS-Anything xserver built-in 8x8/8x16 font (ported from YiYiYa xwin/font.c). */
#ifndef OA_XSERVER_XFONT_H
#define OA_XSERVER_XFONT_H

typedef unsigned char u8;
typedef unsigned int u32;

#define FONT_WIDTH_8 8
#define FONT_HEIGHT_8 8
#define FONT_WIDTH_16 8
#define FONT_HEIGHT_16 16

extern const u8 font8x8[128][8];
extern const u8 font8x16[128][16];

u32 xfont_get_width(u32 size);
u32 xfont_get_height(u32 size);
const u8 *xfont_get_glyph(char ch, u32 size);

#endif
