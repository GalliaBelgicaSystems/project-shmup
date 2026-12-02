// Raw GBA SRAM access (32 KB battery-backed at 0x0E000000, 8-bit bus).
// This module only moves bytes and validates magic+checksum; the save
// format itself lives in game.c (it owns the run state). Blob reads are
// ~116 bytes, cheap enough to call on garage-save, game-over and boot.
#pragma once
#include "gba.h"

#define SAVE_SIZE 116

// Returns 1 on success.
int save_write(const u8 *src);
int save_read(u8 *dst);   // 1 only when magic matches AND checksum passes
void save_wipe(void);     // invalidate (fresh boot / fresh START after death)
