#pragma once
#include <stdint.h>
#include <stdlib.h>

// Packed backing store for the Switch port. All generated guest units must
// include the same ppc.h as the runtime. Never wrap an invalid EA into MEM2.
#define PMCS_NX_BYTES 0x75840000u
static inline uint32_t pmcs_nx_offset(uint32_t ea) {
    if (ea < 0x70000000u) return ea;
    if (ea-0x7f000000u < 0x01000000u) return 0x70000000u + (ea-0x7f000000u); // mods
    if (ea-0xe0000000u < 0x02800000u) return 0x71000000u + (ea-0xe0000000u); // foreground
    if (ea-0xf4000000u < 0x02000000u) return 0x73800000u + (ea-0xf4000000u); // MEM1
    if (ea-0xc0000000u < 0x00040000u) return 0x75800000u + (ea-0xc0000000u); // imports
    abort();
}
static inline uint32_t pmcs_nx_ea(uint32_t offset) {
    if (offset < 0x70000000u) return offset;
    if (offset < 0x71000000u) return 0x7f000000u + (offset-0x70000000u);
    if (offset < 0x73800000u) return 0xe0000000u + (offset-0x71000000u);
    if (offset < 0x75800000u) return 0xf4000000u + (offset-0x73800000u);
    if (offset < PMCS_NX_BYTES) return 0xc0000000u + (offset-0x75800000u);
    abort();
}
