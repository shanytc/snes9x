/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "layer_stack.hpp"
#include "viewer_source.hpp"

#include "snes9x.h"
#include "memmap.h"
#include "ppu.h"
#include "sgb/sgb.h"

#include <algorithm>
#include <utility>

namespace layerstack
{

namespace
{

/* Layer pixels are packed: bit 31 set for a non-zero colour index, bits
 * 28-30 the pixel's priority, the low 24 bits its colour. */
constexpr uint32_t kOpaque = 0x80000000u;
constexpr int kMetaShift = 28;

inline uint32_t pack(Pixel color, int meta, bool opaque)
{
    return (color & 0x00FFFFFFu) | ((uint32_t)(meta & 7) << kMetaShift) | (opaque ? kOpaque : 0);
}

inline int meta_of(uint32_t p) { return (int)((p >> kMetaShift) & 7); }
inline Pixel color_of(uint32_t p) { return 0xFF000000u | (p & 0x00FFFFFFu); }

bool contains(const std::vector<int> &v, int id)
{
    return std::find(v.begin(), v.end(), id) != v.end();
}

void freeze(Order &order, const std::vector<int> &hardware)
{
    if (order.custom)
        return;
    order.ids = hardware;
    for (int id = 0; id < order.count; id++)
        if (!contains(order.ids, id))
            order.ids.push_back(id);
    order.custom = true;
}

/* The listed rows the user hasn't hidden, front first. */
std::vector<int> shown_rows(const Order &order, const std::vector<int> &hardware)
{
    std::vector<int> shown;
    for (int id : rows(order, hardware))
        if (row_visible(order, id))
            shown.push_back(id);
    return shown;
}

/* ---- SNES ---------------------------------------------------------------- */

int snes_bpp(int mode, int bg)
{
    static const int table[8][4] = {
        { 2, 2, 2, 2 }, { 4, 4, 2, 0 }, { 4, 4, 0, 0 }, { 8, 4, 0, 0 },
        { 8, 2, 0, 0 }, { 4, 2, 0, 0 }, { 4, 0, 0, 0 }, { 8, 0, 0, 0 },
    };
    return table[mode & 7][bg & 3];
}

/* gfx.cpp's depths, higher in front, 0 where the mode has no such row:
 * DO_BG's Zh/Zl, the Mode 7 ops' 7 and 11/3, DrawOBJS(D + 4) for sprites. */
int snes_depth(int mode, int id)
{
    if (id >= kOBJ0)
        return 4 + (id - kOBJ0) * 4;

    const int bg = id / 2;
    const bool high = (id & 1) != 0;
    switch (mode & 7)
    {
    case 0:
    {
        static const int depth[4][2] = { { 11, 15 }, { 10, 14 }, { 3, 7 }, { 2, 6 } };
        return depth[bg][high];
    }
    case 1:
        if (bg == 0) return high ? 15 : 11;
        if (bg == 1) return high ? 14 : 10;
        if (bg == 2) return high ? ((S9xViewReg(0x2105) & 0x08) ? 17 : 7) : 3;
        return 0;
    case 7:
        if (id == kBG1Low) return 7;
        if (bg == 1 && (S9xViewReg(0x2133) & 0x40)) return high ? 11 : 3;
        return 0;
    default:
        if (snes_bpp(mode, bg) == 0) return 0;
        if (bg == 0) return high ? 15 : 7;
        return high ? 11 : 3;
    }
}

struct SnesLayer
{
    int bpp = 0;
    int tile = 8;
    int width = 0, height = 0; // pixels, powers of two
    uint32_t map = 0, chars = 0;
    int hofs = 0, vofs = 0;
};

bool resolve_layer(int mode, int bg, SnesLayer &l)
{
    l.bpp = snes_bpp(mode, bg);
    if (!l.bpp)
        return false;
    l.tile = S9xViewPPU().BG[bg].BGSize ? 16 : 8;
    l.width = ((S9xViewPPU().BG[bg].SCSize & 1) ? 64 : 32) * l.tile;
    l.height = ((S9xViewPPU().BG[bg].SCSize & 2) ? 64 : 32) * l.tile;
    l.map = (uint32_t)(S9xViewPPU().BG[bg].SCBase << 1) & 0xFFFF;
    l.chars = (uint32_t)(S9xViewPPU().BG[bg].NameBase << 1) & 0xFFFF;
    l.hofs = S9xViewPPU().BG[bg].HOffset & 0x3FF;
    l.vofs = S9xViewPPU().BG[bg].VOffset & 0x3FF;
    return true;
}

void decode_planar(uint32_t address, int bpp, uint8_t out[64])
{
    const uint8_t *vram = S9xViewVRAM();
    for (int y = 0; y < 8; y++)
    {
        uint8_t planes[8] = {};
        for (int p = 0; p < bpp; p += 2)
        {
            const uint32_t a = (address + y * 2 + p * 8) & 0xFFFF;
            planes[p] = vram[a];
            planes[p + 1] = vram[(a + 1) & 0xFFFF];
        }
        for (int x = 0; x < 8; x++)
        {
            uint8_t c = 0;
            for (int p = 0; p < bpp; p++)
                c |= ((planes[p] >> (7 - x)) & 1) << p;
            out[y * 8 + x] = c;
        }
    }
}

uint32_t char_address(const SnesLayer &l, unsigned c)
{
    switch (l.bpp)
    {
    case 8:  return (l.chars + c * 64) & 0xFFC0;
    case 4:  return (l.chars + c * 32) & 0xFFE0;
    default: return (l.chars + c * 16) & 0xFFF0;
    }
}

void draw_snes_tile(const SnesLayer &l, uint32_t address, unsigned palette_offset, int priority,
                    bool hflip, bool vflip, const Pixel *palette, uint32_t *dst)
{
    uint8_t tile[64];
    decode_planar(address, l.bpp, tile);
    for (int y = 0; y < 8; y++)
    {
        const uint8_t *src = tile + (vflip ? 7 - y : y) * 8;
        uint32_t *row = dst + (size_t)y * l.width;
        for (int x = 0; x < 8; x++)
        {
            const uint8_t c = src[hflip ? 7 - x : x];
            row[x] = pack(palette[(palette_offset + c) & 0xFF], priority, c != 0);
        }
    }
}

/* Same layout as the single-layer viewer: 32x32-cell screens 0x800 bytes
 * apart, 16x16 cells built from four characters with the flips swapping them. */
void draw_snes_layer(int mode, int bg, const SnesLayer &l, const Pixel *palette,
                     std::vector<uint32_t> &buf)
{
    buf.assign((size_t)l.width * l.height, 0);
    const uint8_t *vram = S9xViewVRAM();
    const int screen_px = 32 * l.tile;
    uint32_t screen = l.map;

    for (int y0 = 0; y0 < l.height; y0 += screen_px)
        for (int x0 = 0; x0 < l.width; x0 += screen_px)
        {
            for (int ty = 0; ty < 32; ty++)
                for (int tx = 0; tx < 32; tx++)
                {
                    const uint32_t a = (screen + (ty * 32 + tx) * 2) & 0xFFFF;
                    const uint16_t entry = (uint16_t)(vram[a] | (vram[(a + 1) & 0xFFFF] << 8));
                    const unsigned c = entry & 0x3FF;
                    const unsigned pal = (entry >> 10) & 7;
                    const int priority = (entry >> 13) & 1;
                    const bool hflip = (entry & 0x4000) != 0;
                    const bool vflip = (entry & 0x8000) != 0;

                    unsigned offset = 0;
                    if (l.bpp == 2)
                        offset = pal * 4 + (mode == 0 ? bg * 32 : 0);
                    else if (l.bpp == 4)
                        offset = pal * 16;

                    uint32_t *dst = buf.data() + (size_t)(y0 + ty * l.tile) * l.width + x0 + tx * l.tile;
                    if (l.tile == 8)
                    {
                        draw_snes_tile(l, char_address(l, c), offset, priority, hflip, vflip, palette, dst);
                        continue;
                    }
                    unsigned c1 = c, c2 = (c & 0x3F0) | ((c + 1) & 0x00F);
                    if (hflip)
                        std::swap(c1, c2);
                    unsigned c3 = c1 + 0x10, c4 = c2 + 0x10;
                    if (vflip)
                    {
                        std::swap(c1, c3);
                        std::swap(c2, c4);
                    }
                    const size_t down = (size_t)8 * l.width;
                    draw_snes_tile(l, char_address(l, c1), offset, priority, hflip, vflip, palette, dst);
                    draw_snes_tile(l, char_address(l, c2), offset, priority, hflip, vflip, palette, dst + 8);
                    draw_snes_tile(l, char_address(l, c3), offset, priority, hflip, vflip, palette, dst + down);
                    draw_snes_tile(l, char_address(l, c4), offset, priority, hflip, vflip, palette, dst + down + 8);
                }
            screen = (screen + 0x800) & 0xFFFF;
        }
}

/* BG1 from the colour, EXTBG's BG2 from bit 7 (priority) and bits 0-6. */
void draw_mode7_layers(bool bg1, bool bg2, const Pixel *palette, Canvas &out)
{
    if (bg1)
        out.layer[0].assign((size_t)1024 * 1024, 0);
    if (bg2)
        out.layer[1].assign((size_t)1024 * 1024, 0);

    const uint8_t *vram = S9xViewVRAM();
    for (int ty = 0; ty < 128; ty++)
        for (int tx = 0; tx < 128; tx++)
        {
            const uint8_t c = vram[(ty * 128 + tx) * 2];
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++)
                {
                    const uint8_t pix = vram[(c * 128 + 1 + y * 16 + x * 2) & 0xFFFF];
                    const size_t at = (size_t)(ty * 8 + y) * 1024 + tx * 8 + x;
                    if (bg1)
                        out.layer[0][at] = pack(palette[pix], 0, pix != 0);
                    if (bg2)
                        out.layer[1][at] = pack(palette[pix & 0x7F], pix >> 7, (pix & 0x7F) != 0);
                }
        }
}

void snes_sprite_size(int select, bool large, int *w, int *h)
{
    static const int sizes[8][4] = {
        { 8, 8, 16, 16 }, { 8, 8, 32, 32 }, { 8, 8, 64, 64 }, { 16, 16, 32, 32 },
        { 16, 16, 64, 64 }, { 32, 32, 64, 64 }, { 16, 32, 32, 64 }, { 16, 32, 32, 32 },
    };
    const int *s = sizes[select & 7];
    *w = large ? s[2] : s[0];
    *h = large ? s[3] : s[1];
}

/* The visible screen's sprite pixels, first object in the priority rotation
 * winning each pixel as on hardware, among the priorities still shown. */
void draw_snes_sprites(const bool shown[kSnesRowCount], int screen_h, const Pixel *palette,
                       std::vector<uint32_t> &obj)
{
    obj.assign((size_t)256 * screen_h, 0);
    const uint8_t *oam = S9xViewPPU().OAMData;
    const int first = S9xViewPPU().FirstSprite & 127;

    for (int i = 0; i < 128; i++)
    {
        const int s = (first + i) & 127;
        const uint8_t d1 = oam[s * 4 + 1], d2 = oam[s * 4 + 2], d3 = oam[s * 4 + 3];
        const uint8_t high = oam[512 + (s >> 2)];
        const int shift = (s & 3) * 2;
        const int priority = (d3 >> 4) & 3;
        if (!shown[kOBJ0 + priority])
            continue;

        int x = oam[s * 4] | (((high >> shift) & 1) << 8);
        if (x & 0x100)
            x |= ~0x1FF;
        const uint16_t name = (uint16_t)(d2 | ((d3 & 1) << 8));
        const int pal = 128 + ((d3 >> 1) & 7) * 16;
        const bool hflip = (d3 & 0x40) != 0, vflip = (d3 & 0x80) != 0;
        int w, h;
        snes_sprite_size(S9xViewPPU().OBJSizeSelect, ((high >> (shift + 1)) & 1) != 0, &w, &h);

        const int across = w / 8, down = h / 8;
        for (int ty = 0; ty < down; ty++)
            for (int tx = 0; tx < across; tx++)
            {
                const int dx = hflip ? across - 1 - tx : tx;
                const int dy = vflip ? down - 1 - ty : ty;
                const uint16_t sub = (uint16_t)((name & 0x100) | ((name + dy * 16) & 0x0F0) |
                                                ((name + dx) & 0x00F));
                uint32_t address = S9xViewPPU().OBJNameBase + (sub & 0x3FF) * 32;
                if (sub & 0x100)
                    address += S9xViewPPU().OBJNameSelect;
                uint8_t tile[64];
                decode_planar(address & 0xFFFF, 4, tile);

                for (int yy = 0; yy < 8; yy++)
                {
                    const int line = (d1 + ty * 8 + yy) & 255;
                    if (line >= screen_h)
                        continue;
                    const uint8_t *src = tile + (vflip ? 7 - yy : yy) * 8;
                    uint32_t *row = obj.data() + (size_t)line * 256;
                    for (int xx = 0; xx < 8; xx++)
                    {
                        const int px = x + tx * 8 + xx;
                        if (px < 0 || px >= 256 || (row[px] & kOpaque))
                            continue;
                        const uint8_t c = src[hflip ? 7 - xx : xx];
                        if (c)
                            row[px] = pack(palette[(pal + c) & 0xFF], priority, true);
                    }
                }
            }
    }
}

/* ---- Game Boy ------------------------------------------------------------ */

Pixel rgb555(uint16_t c)
{
    const uint32_t r = c & 0x1F, g = (c >> 5) & 0x1F, b = (c >> 10) & 0x1F;
    return 0xFF000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 3) | (g >> 2)) << 8) |
           ((b << 3) | (b >> 2));
}

void gray_palette(uint8_t reg, Pixel pal[4])
{
    for (int i = 0; i < 4; i++)
    {
        const uint32_t v = (uint32_t)(3 - ((reg >> (i * 2)) & 3)) * 85;
        pal[i] = 0xFF000000u | (v << 16) | (v << 8) | v;
    }
}

void cgb_palettes(const uint8_t *ram, Pixel out[8][4])
{
    for (int p = 0; p < 8; p++)
    {
        if (!ram)
        {
            gray_palette(0xE4, out[p]);
            continue;
        }
        for (int c = 0; c < 4; c++)
            out[p][c] = rgb555((uint16_t)(ram[p * 8 + c * 2] | (ram[p * 8 + c * 2 + 1] << 8)));
    }
}

/* One 32x32 map, packed with CGB attribute bit 7 as the priority. */
void draw_gb_map(const uint8_t *vram, bool cgb, uint16_t base, bool unsigned_tiles,
                 const Pixel pal[8][4], std::vector<uint32_t> &buf)
{
    buf.assign((size_t)256 * 256, 0);
    for (int ty = 0; ty < 32; ty++)
        for (int tx = 0; tx < 32; tx++)
        {
            const uint16_t index = (uint16_t)(base + ty * 32 + tx);
            const uint8_t number = vram[index];
            const uint8_t attr = cgb ? vram[0x2000 + index] : 0;
            const uint32_t address = (cgb && (attr & 0x08) ? 0x2000u : 0u) +
                                     (unsigned_tiles ? number * 16u : (uint32_t)(0x1000 + (int8_t)number * 16));
            const Pixel *p = pal[attr & 7];
            const int priority = (attr >> 7) & 1;
            const bool hflip = (attr & 0x20) != 0, vflip = (attr & 0x40) != 0;
            for (int y = 0; y < 8; y++)
            {
                const int sy = vflip ? 7 - y : y;
                const uint8_t lo = vram[address + sy * 2], hi = vram[address + sy * 2 + 1];
                uint32_t *row = buf.data() + (size_t)(ty * 8 + y) * 256 + tx * 8;
                for (int x = 0; x < 8; x++)
                {
                    const int bit = hflip ? x : 7 - x;
                    const int c = ((lo >> bit) & 1) | (((hi >> bit) & 1) << 1);
                    row[x] = pack(p[c], priority, c != 0);
                }
            }
        }
}

/* The 160x144 screen's sprite pixels. DMG: lowest X wins, then lowest OAM
 * index; CGB: lowest index. Priority is settled before the BG test, as on
 * hardware, among the sprites whose row is shown. */
void draw_gb_sprites(const uint8_t *vram, const uint8_t *oam, bool cgb, uint8_t lcdc,
                     const bool shown[kGbRowCount], const Pixel obj_pal[8][4],
                     const Pixel obp0[4], const Pixel obp1[4], std::vector<uint32_t> &obj)
{
    obj.assign((size_t)160 * 144, 0);
    const int h = (lcdc & 0x04) ? 16 : 8;

    int order[40];
    for (int i = 0; i < 40; i++)
        order[i] = i;
    if (!cgb)
        std::stable_sort(order, order + 40, [oam](int a, int b) { return oam[a * 4 + 1] < oam[b * 4 + 1]; });

    for (int s : order)
    {
        const int flags = oam[s * 4 + 3];
        const int behind = (flags >> 7) & 1;
        if (!shown[behind ? kGbObjBehind : kGbObjAbove])
            continue;
        const int sx0 = oam[s * 4 + 1] - 8, sy0 = oam[s * 4] - 16;
        const int number = h == 16 ? (oam[s * 4 + 2] & 0xFE) : oam[s * 4 + 2];
        const uint32_t bank = (cgb && (flags & 0x08)) ? 0x2000u : 0u;
        const Pixel *p = cgb ? obj_pal[flags & 7] : ((flags & 0x10) ? obp1 : obp0);
        const bool hflip = (flags & 0x20) != 0, vflip = (flags & 0x40) != 0;

        for (int r = 0; r < h; r++)
        {
            const int line = sy0 + r;
            if (line < 0 || line >= 144)
                continue;
            const int src = vflip ? h - 1 - r : r;
            const uint32_t address = bank + number * 16 + src * 2;
            const uint8_t lo = vram[address], hi = vram[address + 1];
            uint32_t *row = obj.data() + (size_t)line * 160;
            for (int x = 0; x < 8; x++)
            {
                const int px = sx0 + x;
                if (px < 0 || px >= 160 || (row[px] & kOpaque))
                    continue;
                const int bit = hflip ? x : 7 - x;
                const int c = ((lo >> bit) & 1) | (((hi >> bit) & 1) << 1);
                if (c)
                    row[px] = pack(p[c], behind, true);
            }
        }
    }
}

} // namespace

/* ---- The order ----------------------------------------------------------- */

bool row_visible(const Order &order, int id)
{
    return id >= 0 && id < 32 && !((order.hidden >> id) & 1);
}

void set_row_visible(Order &order, int id, bool visible)
{
    if (id < 0 || id >= 32)
        return;
    if (visible)
        order.hidden &= ~(1u << id);
    else
        order.hidden |= 1u << id;
}

std::vector<int> rows(const Order &order, const std::vector<int> &hardware)
{
    if (!order.custom)
        return hardware;
    std::vector<int> out;
    for (int id : order.ids)
        if (contains(hardware, id))
            out.push_back(id);
    return out;
}

void move_row(Order &order, const std::vector<int> &hardware, int id, int before)
{
    if (id == before)
        return;
    freeze(order, hardware);
    std::vector<int> &ids = order.ids;
    auto it = std::find(ids.begin(), ids.end(), id);
    if (it == ids.end())
        return;
    ids.erase(it);
    ids.insert(before < 0 ? ids.end() : std::find(ids.begin(), ids.end(), before), id);
}

void step_row(Order &order, const std::vector<int> &hardware, int id, int delta)
{
    const std::vector<int> listed = rows(order, hardware);
    const auto it = std::find(listed.begin(), listed.end(), id);
    if (it == listed.end())
        return;
    const int at = (int)(it - listed.begin());
    const int n = (int)listed.size();
    if (delta < 0 && at > 0)
        move_row(order, hardware, id, listed[at - 1]);
    else if (delta > 0 && at + 1 < n)
        move_row(order, hardware, id, at + 2 < n ? listed[at + 2] : -1);
}

void step_rows(Order &order, const std::vector<int> &hardware, const std::vector<int> &ids, int delta)
{
    std::vector<int> listed = rows(order, hardware);
    const int n = (int)listed.size();
    if (delta < 0)
    {
        for (int at = 1; at < n; at++)
            if (contains(ids, listed[at]) && !contains(ids, listed[at - 1]))
            {
                move_row(order, hardware, listed[at], listed[at - 1]);
                std::swap(listed[at], listed[at - 1]);
            }
    }
    else if (delta > 0)
    {
        for (int at = n - 2; at >= 0; at--)
            if (contains(ids, listed[at]) && !contains(ids, listed[at + 1]))
            {
                move_row(order, hardware, listed[at], at + 2 < n ? listed[at + 2] : -1);
                std::swap(listed[at], listed[at + 1]);
            }
    }
}

void reset(Order &order)
{
    order.custom = false;
    order.ids.clear();
    order.hidden = 0;
}

/* ---- SNES ---------------------------------------------------------------- */

std::vector<int> snes_hardware_rows(int mode)
{
    std::vector<int> ids;
    for (int id = 0; id < kSnesRowCount; id++)
        if (snes_depth(mode, id))
            ids.push_back(id);
    std::stable_sort(ids.begin(), ids.end(),
                     [mode](int a, int b) { return snes_depth(mode, a) > snes_depth(mode, b); });
    return ids;
}

const char *snes_row_name(int id, int mode)
{
    if ((mode & 7) == 7)
    {
        switch (id)
        {
        case kBG1Low:  return "BG1";
        case kBG2High: return "BG2 high (EXTBG)";
        case kBG2Low:  return "BG2 low (EXTBG)";
        }
    }
    switch (id)
    {
    case kBG1Low:  return "BG1 low";
    case kBG1High: return "BG1 high";
    case kBG2Low:  return "BG2 low";
    case kBG2High: return "BG2 high";
    case kBG3Low:  return "BG3 low";
    case kBG3High: return "BG3 high";
    case kBG4Low:  return "BG4 low";
    case kBG4High: return "BG4 high";
    case kOBJ0:    return "Sprites priority 0";
    case kOBJ1:    return "Sprites priority 1";
    case kOBJ2:    return "Sprites priority 2";
    case kOBJ3:    return "Sprites priority 3";
    }
    return "";
}

int render_snes(const SnesParams &params, const Order &order, Canvas &out)
{
    const int mode = params.mode & 7;
    const std::vector<int> shown = shown_rows(order, snes_hardware_rows(mode));
    bool on[kSnesRowCount] = {};
    for (int id : shown)
        on[id] = true;

    int base = params.base_bg & 3;
    SnesLayer layer[4];
    int width, height, base_h, base_v;

    if (mode == 7)
    {
        base = 0;
        width = height = 1024;
        base_h = ((int)S9xViewPPU().M7HOFS << 19) >> 19; // 13-bit signed, as tileimpl.h reads it
        base_v = ((int)S9xViewPPU().M7VOFS << 19) >> 19;
        for (SnesLayer &l : layer)
            l = SnesLayer();
        layer[0].width = layer[0].height = layer[1].width = layer[1].height = 1024;
        draw_mode7_layers(on[kBG1Low], on[kBG2Low] || on[kBG2High], params.palette, out);
    }
    else
    {
        bool have[4];
        for (int bg = 0; bg < 4; bg++)
            have[bg] = resolve_layer(mode, bg, layer[bg]);
        if (!have[base])
            base = 0;
        width = layer[base].width;
        height = layer[base].height;
        base_h = layer[base].hofs;
        base_v = layer[base].vofs;
        for (int bg = 0; bg < 4; bg++)
            if (have[bg] && (on[bg * 2] || on[bg * 2 + 1]))
                draw_snes_layer(mode, bg, layer[bg], params.palette, out.layer[bg]);
    }

    const int screen_h = S9xViewPPU().ScreenHeight > 224 ? 239 : 224;
    const bool sprites = on[kOBJ0] || on[kOBJ1] || on[kOBJ2] || on[kOBJ3];
    if (sprites)
        draw_snes_sprites(on, screen_h, params.palette, out.obj);

    struct Source
    {
        const uint32_t *buf; // nullptr for sprites
        int width, wmask, hmask, dx, dy, meta;
    };
    std::vector<Source> sources;
    for (int id : shown)
    {
        Source s{};
        if (id >= kOBJ0)
        {
            s.meta = id - kOBJ0;
        }
        else
        {
            const SnesLayer &l = layer[id / 2];
            s.buf = out.layer[id / 2].data();
            s.width = l.width;
            s.wmask = l.width - 1;
            s.hmask = l.height - 1;
            if (mode != 7)
            {
                s.dx = l.hofs - base_h; // the scroll gap between it and the base layer
                s.dy = l.vofs - base_v;
            }
            s.meta = id & 1;
        }
        sources.push_back(s);
    }

    out.width = width;
    out.height = height;
    out.pixels.resize((size_t)width * height);

    std::vector<const uint32_t *> row_of(sources.size());
    for (int y = 0; y < height; y++)
    {
        /* BG rows show VOFS + 1 on line 0, and an object at Y starts on line Y. */
        const int line = (y - base_v - 1) & (height - 1);
        const uint32_t *obj_row = (sprites && line < screen_h) ? out.obj.data() + (size_t)line * 256 : nullptr;
        for (size_t k = 0; k < sources.size(); k++)
            if (sources[k].buf)
                row_of[k] = sources[k].buf + (size_t)((y + sources[k].dy) & sources[k].hmask) * sources[k].width;

        Pixel *dst = out.pixels.data() + (size_t)y * width;
        for (int x = 0; x < width; x++)
        {
            Pixel color = params.background;
            for (size_t k = 0; k < sources.size(); k++)
            {
                uint32_t e;
                if (sources[k].buf)
                    e = row_of[k][(x + sources[k].dx) & sources[k].wmask];
                else
                {
                    const int column = (x - base_h) & (width - 1);
                    if (!obj_row || column >= 256)
                        continue;
                    e = obj_row[column];
                }
                if ((e & kOpaque) && meta_of(e) == sources[k].meta)
                {
                    color = color_of(e);
                    break;
                }
            }
            dst[x] = color;
        }
    }
    return base;
}

/* ---- Game Boy ------------------------------------------------------------ */

std::vector<int> gb_hardware_rows()
{
    if (!S9xViewGBIsCgb())
        return { kGbObjAbove, kGbWindow, kGbBg, kGbObjBehind };
    SgbPpuRegs r;
    S9xViewGBPpuRegs(&r);
    if (r.lcdc & 0x01)
        return { kGbWindowPriority, kGbBgPriority, kGbObjAbove, kGbWindow, kGbBg, kGbObjBehind };
    return { kGbObjAbove, kGbObjBehind, kGbWindowPriority, kGbBgPriority, kGbWindow, kGbBg };
}

const char *gb_row_name(int id)
{
    switch (id)
    {
    case kGbBgPriority:     return "BG priority tiles";
    case kGbWindowPriority: return "Window priority tiles";
    case kGbObjAbove:       return "Sprites above BG";
    case kGbWindow:         return "Window";
    case kGbBg:             return "BG";
    case kGbObjBehind:      return "Sprites behind BG";
    }
    return "";
}

void render_gb(const GbParams &params, const Order &order, Canvas &out)
{
    out.width = out.height = 256;
    out.pixels.assign((size_t)256 * 256, params.background);

    const uint8_t *vram = S9xViewGBVRAM();
    const uint8_t *oam = S9xViewGBOAM();
    if (!vram)
        return;

    SgbPpuRegs r;
    S9xViewGBPpuRegs(&r);
    const bool cgb = S9xViewGBIsCgb();
    const std::vector<int> shown = shown_rows(order, gb_hardware_rows());
    bool on[kGbRowCount] = {};
    for (int id : shown)
        on[id] = true;

    Pixel bg_pal[8][4], obj_pal[8][4], obp0[4], obp1[4];
    if (cgb)
    {
        cgb_palettes(S9xViewGBCgbBgPal(), bg_pal);
        cgb_palettes(S9xViewGBCgbObjPal(), obj_pal);
    }
    else
    {
        gray_palette(r.bgp, bg_pal[0]);
        gray_palette(r.obp0, obp0);
        gray_palette(r.obp1, obp1);
    }

    const bool unsigned_tiles = params.tile_data == 1 ? true
                              : params.tile_data == 2 ? false
                                                      : (r.lcdc & 0x10) != 0;
    draw_gb_map(vram, cgb, (r.lcdc & 0x08) ? 0x1C00 : 0x1800, unsigned_tiles, bg_pal, out.layer[0]);

    /* The window replaces the BG where it is open, unless both its rows are hidden. */
    const bool window = (r.lcdc & 0x20) && r.wx <= 166 && r.wy <= 143 &&
                        (on[kGbWindow] || on[kGbWindowPriority]);
    if (window)
        draw_gb_map(vram, cgb, (r.lcdc & 0x40) ? 0x1C00 : 0x1800, unsigned_tiles, bg_pal, out.layer[1]);

    const bool sprites = oam && (on[kGbObjAbove] || on[kGbObjBehind]);
    if (sprites)
        draw_gb_sprites(vram, oam, cgb, r.lcdc, on, obj_pal, obp0, obp1, out.obj);

    const int wx = r.wx - 7;
    for (int y = 0; y < 256; y++)
    {
        const int sy = (y - r.scy) & 255;
        Pixel *dst = out.pixels.data() + (size_t)y * 256;
        for (int x = 0; x < 256; x++)
        {
            const int sx = (x - r.scx) & 255;
            const bool on_screen = sx < 160 && sy < 144;
            const bool in_window = window && on_screen && sx >= wx && sy >= r.wy;
            const uint32_t plane = in_window
                ? out.layer[1][(size_t)((sy - r.wy) & 255) * 256 + ((sx - wx) & 255)]
                : out.layer[0][(size_t)y * 256 + x];
            const uint32_t sprite = (sprites && on_screen) ? out.obj[(size_t)sy * 160 + sx] : 0;
            const int plane_meta = meta_of(plane);

            bool hit = false;
            Pixel color = 0;
            for (int id : shown)
            {
                switch (id)
                {
                case kGbBgPriority:     hit = !in_window && (plane & kOpaque) && plane_meta == 1; break;
                case kGbWindowPriority: hit = in_window && (plane & kOpaque) && plane_meta == 1; break;
                case kGbBg:             hit = !in_window && (plane & kOpaque) && plane_meta == 0; break;
                case kGbWindow:         hit = in_window && (plane & kOpaque) && plane_meta == 0; break;
                case kGbObjAbove:       hit = (sprite & kOpaque) && meta_of(sprite) == 0; break;
                case kGbObjBehind:      hit = (sprite & kOpaque) && meta_of(sprite) == 1; break;
                }
                if (hit)
                {
                    color = color_of(id == kGbObjAbove || id == kGbObjBehind ? sprite : plane);
                    break;
                }
            }
            if (!hit)
            {
                /* Colour 0 is the bottom of the stack, from the BG or window above it. */
                const int plane_row = in_window ? (plane_meta ? kGbWindowPriority : kGbWindow)
                                                : (plane_meta ? kGbBgPriority : kGbBg);
                const bool zero_shown = !(plane & kOpaque) && on[plane_row];
                color = (zero_shown && !params.key_color0) ? color_of(plane) : params.background;
            }
            dst[x] = color;
        }
    }
}

/* ---- Profiles ------------------------------------------------------------
 *   [snes:Zelda overworld]
 *   order=OBJ3 BG1H BG2H OBJ2 BG1L BG2L OBJ1 BG3H OBJ0 BG3L   (or "hardware")
 *   hidden=BG3H BG3L
 * Rows are named, not numbered, so the file survives new rows. */

namespace
{

const char *const kSnesTokens[kSnesRowCount] = {
    "BG1L", "BG1H", "BG2L", "BG2H", "BG3L", "BG3H", "BG4L", "BG4H", "OBJ0", "OBJ1", "OBJ2", "OBJ3",
};
const char *const kGbTokens[kGbRowCount] = { "BGP", "WINP", "OBJA", "WIN", "BG", "OBJB" };

const char *system_tag(int system)
{
    switch (system)
    {
    case kProfileGb:  return "gb";
    case kProfileGbc: return "gbc";
    case kProfileSgb: return "sgb";
    default:          return "snes";
    }
}
bool gb_rows(int system) { return system == kProfileGb || system == kProfileGbc || system == kProfileSgb; }
int system_rows(int system) { return gb_rows(system) ? (int)kGbRowCount : (int)kSnesRowCount; }
const char *const *system_tokens(int system) { return gb_rows(system) ? kGbTokens : kSnesTokens; }

struct Section
{
    std::string tag, name;
    std::vector<std::string> lines;
};

std::string trim(const std::string &s)
{
    const size_t a = s.find_first_not_of(" \t");
    if (a == std::string::npos)
        return "";
    return s.substr(a, s.find_last_not_of(" \t") - a + 1);
}

std::vector<Section> split_sections(const std::string &text)
{
    std::vector<Section> out;
    size_t pos = 0;
    while (pos < text.size())
    {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos)
            end = text.size();
        std::string line = trim(text.substr(pos, end - pos));
        pos = end + 1;
        if (!line.empty() && line.back() == '\r')
            line = trim(line.substr(0, line.size() - 1));
        if (line.size() >= 2 && line.front() == '[' && line.back() == ']')
        {
            const std::string head = line.substr(1, line.size() - 2);
            const size_t colon = head.find(':');
            if (colon == std::string::npos)
                out.push_back({ "", head, {} });
            else
                out.push_back({ head.substr(0, colon), head.substr(colon + 1), {} });
        }
        else if (!out.empty() && !line.empty() && line[0] != '#' && line[0] != ';')
            out.back().lines.push_back(line);
    }
    return out;
}

std::string value_of(const Section &s, const std::string &key)
{
    for (const std::string &line : s.lines)
        if (line.size() > key.size() && line.compare(0, key.size(), key) == 0 && line[key.size()] == '=')
            return trim(line.substr(key.size() + 1));
    return "";
}

std::vector<int> parse_rows(int system, const std::string &value)
{
    std::vector<int> ids;
    size_t pos = 0;
    while (pos < value.size())
    {
        size_t end = value.find_first_of(" ,\t", pos);
        if (end == std::string::npos)
            end = value.size();
        const std::string token = value.substr(pos, end - pos);
        pos = end + 1;
        for (int id = 0; id < system_rows(system); id++)
            if (token == system_tokens(system)[id] && !contains(ids, id))
                ids.push_back(id);
    }
    return ids;
}

Order decode(const Section &s, int system)
{
    Order order(system_rows(system));
    const std::string rows = value_of(s, "order");
    if (!rows.empty() && rows != "hardware")
    {
        order.ids = parse_rows(system, rows);
        for (int id = 0; id < order.count; id++)
            if (!contains(order.ids, id))
                order.ids.push_back(id);
        order.custom = true;
    }
    for (int id : parse_rows(system, value_of(s, "hidden")))
        order.hidden |= 1u << id;
    return order;
}

void encode(const Order &order, int system, Section &s)
{
    std::string rows = "order=", hidden = "hidden=";
    if (!order.custom)
        rows += "hardware";
    for (size_t i = 0; order.custom && i < order.ids.size(); i++)
        rows += std::string(i ? " " : "") + system_tokens(system)[order.ids[i]];
    for (int id = 0; id < system_rows(system); id++)
        if (!row_visible(order, id))
            hidden += std::string(hidden.size() > 7 ? " " : "") + system_tokens(system)[id];
    s.lines = { rows, hidden };
}

} // namespace

int gb_profile_system()
{
    if (Settings.SGB_BIOSModeActive)
        return kProfileSgb;
    return S9xSGBIsCgb() ? kProfileGbc : kProfileGb; // the game running now, frozen or not
}

std::string profile_name(const std::string &name)
{
    std::string out;
    for (char c : name)
        if (c != '\r' && c != '\n' && c != '[' && c != ']')
            out += c;
    return trim(out);
}

std::vector<Profile> parse_profiles(const std::string &text, int system)
{
    std::vector<Profile> out;
    for (const Section &s : split_sections(text))
    {
        if (s.tag != system_tag(system) || s.name.empty())
            continue;
        auto same = std::find_if(out.begin(), out.end(), [&](const Profile &p) { return p.name == s.name; });
        if (same != out.end())
            same->order = decode(s, system); // the last one wins, as store_profile writes it
        else
            out.push_back({ s.name, decode(s, system) });
    }
    std::sort(out.begin(), out.end(), [](const Profile &a, const Profile &b) { return a.name < b.name; });
    return out;
}

std::string store_profile(const std::string &text, int system, const std::string &name,
                          const Order *order)
{
    const std::string clean = profile_name(name);
    std::vector<Section> sections = split_sections(text);
    sections.erase(std::remove_if(sections.begin(), sections.end(),
                                  [&](const Section &s) { return s.tag == system_tag(system) && s.name == clean; }),
                   sections.end());
    if (order && !clean.empty())
    {
        Section s{ system_tag(system), clean, {} };
        encode(*order, system, s);
        sections.push_back(s);
    }

    std::string out = "# SuperSnes9x tilemap viewer Layer stack profiles\n";
    for (const Section &s : sections)
    {
        out += "\n[" + (s.tag.empty() ? s.name : s.tag + ":" + s.name) + "]\n";
        for (const std::string &line : s.lines)
            out += line + "\n";
    }
    return out;
}

} // namespace layerstack
