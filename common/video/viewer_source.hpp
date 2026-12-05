/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#pragma once
#include "snes9x.h"
#include "memmap.h"
#include "ppu.h"
#include "sa1.h"
#include "sgb/sgb.h"
#include <cstdint>
#include <cstring>
#include <vector>

/* What the debug viewers draw from: the live machine, or the copy a viewer
 * took when its Auto update went off, so nothing done in that viewer pulls in
 * a newer frame. A port points the slot at a viewer's copy while that viewer
 * handles a message; with the slot null every read below is the live one.
 * Emulation never reads through here. */
struct ViewerFrozen
{
    // SNES picture
    uint8 vram[0x10000];
    SPPU ppu;
    uint8 regs[0x100]; // $2100-$21FF
    // SNES buses: tiles read off the CPU / SA-1 maps or cart RAM
    std::vector<uint8> ram, sram, fill;
    std::vector<uint8 *> map, sa1_map;
    uint8 *bwram;
    // Game Boy
    bool gb_vram_ok, gb_oam_ok, gb_bg_pal_ok, gb_obj_pal_ok, gb_sgb_pal_ok, gb_cgb;
    uint8_t gb_vram[0x4000], gb_oam[0xA0], gb_bg_pal[64], gb_obj_pal[64];
    uint16_t gb_sgb_pal[16];
    SgbPpuRegs gb_regs;
};

inline void S9xViewFreeze(ViewerFrozen &f)
{
    memcpy(f.vram, Memory.VRAM, sizeof f.vram);
    f.ppu = PPU;
    memcpy(f.regs, Memory.FillRAM + 0x2100, sizeof f.regs);
    f.ram.assign(Memory.RAM, Memory.RAM + sizeof Memory.RAM);
    f.sram.assign(Memory.SRAM, Memory.SRAM + Memory.SRAM_SIZE);
    f.fill.assign(Memory.FillRAM, Memory.FillRAM + 0x8000);
    f.map.assign(Memory.Map, Memory.Map + MEMMAP_NUM_BLOCKS);
    f.sa1_map.assign(SA1.Map, SA1.Map + MEMMAP_NUM_BLOCKS);
    f.bwram = Memory.BWRAM;

    auto grab = [](void *dst, const uint8_t *src, size_t n) {
        if (src) memcpy(dst, src, n);
        return src != nullptr;
    };
    f.gb_vram_ok = grab(f.gb_vram, S9xSGBGetVRAM(), sizeof f.gb_vram);
    f.gb_oam_ok = grab(f.gb_oam, S9xSGBGetOAM(), sizeof f.gb_oam);
    f.gb_bg_pal_ok = grab(f.gb_bg_pal, S9xSGBGetCgbBgPal(), sizeof f.gb_bg_pal);
    f.gb_obj_pal_ok = grab(f.gb_obj_pal, S9xSGBGetCgbObjPal(), sizeof f.gb_obj_pal);
    const uint16_t *sgb_pal = S9xSGBGetActivePalettes();
    f.gb_sgb_pal_ok = sgb_pal != nullptr;
    if (sgb_pal)
        memcpy(f.gb_sgb_pal, sgb_pal, sizeof f.gb_sgb_pal);
    f.gb_cgb = S9xSGBIsCgb();
    S9xSGBGetPpuRegs(&f.gb_regs);
}

inline const ViewerFrozen *&S9xViewFrozenSlot()
{
    static const ViewerFrozen *frozen = nullptr;
    return frozen;
}

// Points the slot at `f` (null = live) for its lifetime.
struct S9xViewFrozenScope
{
    explicit S9xViewFrozenScope(const ViewerFrozen *f) : prev(S9xViewFrozenSlot()) { S9xViewFrozenSlot() = f; }
    ~S9xViewFrozenScope() { S9xViewFrozenSlot() = prev; }
    S9xViewFrozenScope(const S9xViewFrozenScope &) = delete;
    S9xViewFrozenScope &operator=(const S9xViewFrozenScope &) = delete;
    const ViewerFrozen *prev;
};

inline const SPPU &S9xViewPPU()
{
    const ViewerFrozen *f = S9xViewFrozenSlot();
    return f ? f->ppu : PPU;
}

inline const uint8 *S9xViewVRAM()
{
    const ViewerFrozen *f = S9xViewFrozenSlot();
    return f ? f->vram : Memory.VRAM;
}

// A PPU register, $2100-$21FF.
inline uint8 S9xViewReg(uint32 addr)
{
    const ViewerFrozen *f = S9xViewFrozenSlot();
    return f ? f->regs[addr & 0xFF] : Memory.FillRAM[addr];
}

inline uint8 *const *S9xViewMap()
{
    const ViewerFrozen *f = S9xViewFrozenSlot();
    return f ? f->map.data() : Memory.Map;
}

inline uint8 *const *S9xViewSA1Map()
{
    const ViewerFrozen *f = S9xViewFrozenSlot();
    return f ? f->sa1_map.data() : SA1.Map;
}

inline uint8 *S9xViewBWRAM()
{
    const ViewerFrozen *f = S9xViewFrozenSlot();
    return f ? f->bwram : Memory.BWRAM;
}

// The byte at live pointer `p`; from the copy when it lies in work RAM, SRAM or FillRAM.
inline uint8 S9xViewByte(const uint8 *p)
{
    const ViewerFrozen *f = S9xViewFrozenSlot();
    if (f)
    {
        if (p >= Memory.RAM && p < Memory.RAM + f->ram.size())
            return f->ram[p - Memory.RAM];
        if (p >= Memory.SRAM && p < Memory.SRAM + f->sram.size())
            return f->sram[p - Memory.SRAM];
        if (p >= Memory.FillRAM && p < Memory.FillRAM + f->fill.size())
            return f->fill[p - Memory.FillRAM];
    }
    return *p;
}

inline const uint8_t *S9xViewGBVRAM()
{
    const ViewerFrozen *f = S9xViewFrozenSlot();
    return f ? (f->gb_vram_ok ? f->gb_vram : nullptr) : S9xSGBGetVRAM();
}

inline const uint8_t *S9xViewGBOAM()
{
    const ViewerFrozen *f = S9xViewFrozenSlot();
    return f ? (f->gb_oam_ok ? f->gb_oam : nullptr) : S9xSGBGetOAM();
}

inline const uint8_t *S9xViewGBCgbBgPal()
{
    const ViewerFrozen *f = S9xViewFrozenSlot();
    return f ? (f->gb_bg_pal_ok ? f->gb_bg_pal : nullptr) : S9xSGBGetCgbBgPal();
}

inline const uint8_t *S9xViewGBCgbObjPal()
{
    const ViewerFrozen *f = S9xViewFrozenSlot();
    return f ? (f->gb_obj_pal_ok ? f->gb_obj_pal : nullptr) : S9xSGBGetCgbObjPal();
}

inline const uint16_t *S9xViewGBSgbPalettes()
{
    const ViewerFrozen *f = S9xViewFrozenSlot();
    return f ? (f->gb_sgb_pal_ok ? f->gb_sgb_pal : nullptr) : S9xSGBGetActivePalettes();
}

inline bool S9xViewGBIsCgb()
{
    const ViewerFrozen *f = S9xViewFrozenSlot();
    return f ? f->gb_cgb : S9xSGBIsCgb();
}

inline void S9xViewGBPpuRegs(SgbPpuRegs *out)
{
    const ViewerFrozen *f = S9xViewFrozenSlot();
    if (!f)
        S9xSGBGetPpuRegs(out);
    else if (out)
        *out = f->gb_regs;
}
