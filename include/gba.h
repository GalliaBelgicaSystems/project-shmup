// Minimal bare-metal GBA hardware definitions, DMA, interrupts, and OAM types.
#pragma once
#include <stdint.h>

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int8_t   s8;
typedef int16_t  s16;
typedef int32_t  s32;

// Section placement attributes (defined in devkitARM's gba_cart.ld):
//   IWRAM_CODE: 32-bit ARM code in zero-wait-state 32 KB internal WRAM.
//   IWRAM_DATA: Initialized data copied to zero-wait-state IWRAM on boot.
//   EWRAM_BSS:  Zero-initialized data in 256 KB external WRAM (saves IWRAM).
#define IWRAM_CODE __attribute__((section(".iwram"), target("arm"), long_call, noinline))
#define IWRAM_CALL __attribute__((long_call))
#define IWRAM_DATA __attribute__((section(".data.iwram")))
#define EWRAM_BSS  __attribute__((section(".sbss")))

#define SCREEN_W 240
#define SCREEN_H 160

#define REG16(a)  (*(volatile u16 *)(a))
#define REG16S(a) (*(volatile s16 *)(a))
#define REG32(a)  (*(volatile u32 *)(a))
#define REG32S(a) (*(volatile s32 *)(a))

// ── Display & BG2 affine registers
#define REG_DISPCNT  REG16(0x04000000)
#define REG_DISPSTAT REG16(0x04000004)
#define REG_VCOUNT   REG16(0x04000006)
#define REG_BG2CNT   REG16(0x0400000C)
#define REG_BG2PA    REG16S(0x04000020)
#define REG_BG2PB    REG16S(0x04000022)
#define REG_BG2PC    REG16S(0x04000024)
#define REG_BG2PD    REG16S(0x04000026)
#define REG_BG2X     REG32S(0x04000028)
#define REG_BG2Y     REG32S(0x0400002C)

#define DCNT_MODE2    2
#define DCNT_OBJ_1D   (1 << 6)
#define DCNT_BLANK    (1 << 7)
#define DCNT_BG2      (1 << 10)
#define DCNT_OBJ      (1 << 12)

#define DSTAT_VBL_IRQ (1 << 3)

// BG2CNT for an affine 128x128-tile (1024x1024 px) wrapping map:
// priority 3 (lowest, behind shadows/sprites/HUD), charblock 0, screenblock 8
#define BG2_AFFINE_1024 (3 | (0 << 2) | (8 << 8) | (1 << 13) | (3 << 14))

// ── Keypad
#define REG_KEYINPUT REG16(0x04000130)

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
#define KEY_MASK   0x03FFu

static inline u16 gba_read_keys(void) {
    return (u16)(~REG_KEYINPUT & KEY_MASK);
}

// ── Interrupts & waitstates
#define REG_IE          REG16(0x04000200)
#define REG_IF          REG16(0x04000202)
#define REG_WAITCNT     REG16(0x04000204)
#define REG_IME         REG16(0x04000208)
#define REG_IFBIOS      REG16(0x03007FF8)
#define REG_IRQ_HANDLER REG32(0x03007FFC)

#define IRQ_VBLANK      (1 << 0)

// Standard commercial GBA ROM waitstates: SRAM 8, WS0 3/1, WS1 4/1, WS2 8/1, Prefetch ON.
#define WAITCNT_OPTIMAL 0x4317u

// BIOS VBlankIntrWait (SWI 0x05): halts CPU in low-power mode until VBlank IRQ fires.
static inline void gba_vblank_wait(void) {
#ifdef __thumb__
    __asm__ volatile ("swi 0x05" ::: "r0", "r1", "r2", "r3", "memory");
#else
    __asm__ volatile ("swi 0x050000" ::: "r0", "r1", "r2", "r3", "memory");
#endif
}

// ── DMA Channel 3 (general-purpose fast memory transfer)
#define REG_DMA3SAD REG32(0x040000D4)
#define REG_DMA3DAD REG32(0x040000D8)
#define REG_DMA3CNT REG32(0x040000DC)

#define DMA_SRC_FIXED (2u << 23)
#define DMA_16        (0u << 26)
#define DMA_32        (1u << 26)
#define DMA_ENABLE    (1u << 31)

static inline void dma3_copy16(volatile void *dst, const void *src, u32 halfwords) {
    __asm__ volatile ("" ::: "memory");
    REG_DMA3CNT = 0;
    REG_DMA3SAD = (u32)src;
    REG_DMA3DAD = (u32)dst;
    REG_DMA3CNT = halfwords | DMA_16 | DMA_ENABLE;
}

static inline void dma3_copy32(volatile void *dst, const void *src, u32 words) {
    __asm__ volatile ("" ::: "memory");
    REG_DMA3CNT = 0;
    REG_DMA3SAD = (u32)src;
    REG_DMA3DAD = (u32)dst;
    REG_DMA3CNT = words | DMA_32 | DMA_ENABLE;
}

static inline void dma3_fill32(volatile void *dst, u32 value, u32 words) {
    volatile u32 fill_val = value;
    __asm__ volatile ("" ::: "memory");
    REG_DMA3CNT = 0;
    REG_DMA3SAD = (u32)&fill_val;
    REG_DMA3DAD = (u32)dst;
    REG_DMA3CNT = words | DMA_SRC_FIXED | DMA_32 | DMA_ENABLE;
}

// ── Video memory (must be written 16 or 32 bits at a time)
#define BG_PAL    ((volatile u16 *)0x05000000)
#define OBJ_PAL   ((volatile u16 *)0x05000200)
#define VRAM      ((volatile u16 *)0x06000000)
#define OBJ_VRAM  ((volatile u16 *)0x06010000)
#define OAM       ((volatile u16 *)0x07000000)

#define RGB15(r, g, b) ((u16)((r) | ((g) << 5) | ((b) << 10)))

// ── OAM structures & attribute bitfields
typedef struct {
    u16 attr0;
    u16 attr1;
    u16 attr2;
    s16 fill;    // interleaved affine parameter slot
} ObjAttr;

typedef struct {
    u16 fill0[3]; s16 pa;
    u16 fill1[3]; s16 pb;
    u16 fill2[3]; s16 pc;
    u16 fill3[3]; s16 pd;
} ObjAffine;

#define ATTR0_Y_MASK     0x00FFu
#define ATTR0_HIDE       (2u << 8)
#define ATTR0_AFFINE_DBL (3u << 8)

#define ATTR1_X_MASK     0x01FFu
#define ATTR1_SIZE_8     (0u << 14)
#define ATTR1_SIZE_16    (1u << 14)

#define ATTR2_PRIO(p)    ((u16)(((p) & 3u) << 10))
#define ATTR2_PALBANK(b) ((u16)(((b) & 15u) << 12))
