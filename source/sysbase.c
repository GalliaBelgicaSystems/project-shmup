// Minimal syscalls glue for bare-metal GBA builds.
//
// devkitARM's gba_crt0.s stores the heap end pointer here on boot
// (used by sbrk in newlib). libgba/libsysbase normally provides it,
// but this ROM links no extra libs, so define it ourselves.
char *fake_heap_end;
