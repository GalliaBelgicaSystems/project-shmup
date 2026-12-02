// Raw SRAM byte pipe: 8-bit reads/writes at 0x0E000000 (mgba persists .sav).
// No division, no buffers here; validation is magic + additive checksum.
#include "save.h"

#define SRAM_BASE ((volatile u8 *)0x0E000000u)

int save_write(const u8 *src) {
    volatile u8 *s = SRAM_BASE;
    for (int i = 0; i < SAVE_SIZE; i++) s[i] = src[i];
    // Read-back verify (guards half-present hardware, costs 116 reads).
    for (int i = 0; i < SAVE_SIZE; i++) {
        if (s[i] != src[i]) return 0;
    }
    return 1;
}

int save_read(u8 *dst) {
    volatile u8 *s = SRAM_BASE;
    for (int i = 0; i < SAVE_SIZE; i++) dst[i] = s[i];
    static const char MAGIC[8] = { 'J','E','T','S','A','V','0','1' };
    for (int i = 0; i < 8; i++) {
        if (dst[i] != (u8)MAGIC[i]) return 0;
    }
    u8 sum = 0;
    for (int i = 0; i < SAVE_SIZE - 1; i++) sum = (u8)(sum + dst[i]);
    if (sum != dst[SAVE_SIZE - 1]) return 0;
    return 1;
}

void save_wipe(void) {
    SRAM_BASE[0] = 0; // magic break: present() and read() now fail
}
