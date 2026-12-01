// Minimal GBA register definitions (just what this project uses).
#pragma once
#include <stdint.h>

typedef uint8_t u8;   typedef uint16_t u16;  typedef uint32_t u32;
typedef int8_t  s8;   typedef int16_t  s16;  typedef int32_t  s32;

#define REG16(a)  (*(volatile u16 *)(a))
#define REG32S(a) (*(volatile s32 *)(a))
#define REG16S(a) (*(volatile s16 *)(a))

#define REG_DISPCNT  REG16(0x04000000)
#define REG_VCOUNT   REG16(0x04000006)
#define REG_BG2CNT   REG16(0x0400000C)
#define REG_BG2PA    REG16S(0x04000020)
#define REG_BG2PB    REG16S(0x04000022)
#define REG_BG2PC    REG16S(0x04000024)
#define REG_BG2PD    REG16S(0x04000026)
#define REG_BG2X     REG32S(0x04000028)
#define REG_BG2Y     REG32S(0x0400002C)
#define REG_KEYINPUT REG16(0x04000130)

#define DCNT_MODE2   2
#define DCNT_OBJ_1D  (1 << 6)
#define DCNT_BLANK   (1 << 7)
#define DCNT_BG2     (1 << 10)
#define DCNT_OBJ     (1 << 12)

// BG2CNT for an affine 128x128-tile (1024x1024 px) wrapping map:
// tiles at charblock 0, map at screenblock 8
#define BG2_AFFINE_1024 ((0 << 2) | (8 << 8) | (1 << 13) | (3 << 14))

#define KEY_A      (1 << 0)
#define KEY_B      (1 << 1)
#define KEY_SELECT (1 << 2)
#define KEY_START  (1 << 3)
#define KEY_RIGHT  (1 << 4)
#define KEY_LEFT   (1 << 5)
#define KEY_UP     (1 << 6)
#define KEY_DOWN   (1 << 7)
#define KEY_R      (1 << 8)
#define KEY_L      (1 << 9)

// Video memory must be written 16 bits at a time (byte writes are ignored or duplicated).
#define BG_PAL    ((volatile u16 *)0x05000000)
#define OBJ_PAL   ((volatile u16 *)0x05000200)
#define VRAM      ((volatile u16 *)0x06000000)
#define OBJ_VRAM  ((volatile u16 *)0x06010000)
#define OAM       ((volatile u16 *)0x07000000)

#define RGB15(r, g, b) ((u16)((r) | ((g) << 5) | ((b) << 10)))
