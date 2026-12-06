/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#pragma once
#include <cstdint>
#include <string>
#include <vector>

/* The tilemap viewers' priority manager ("Layer stack"): every layer of the
 * picture, sprites included, drawn into one map-sized canvas, front to back
 * in an order the user can rearrange and thin out. Shared by win32, Qt and
 * GTK so the three draw the same picture; the windows only list the rows. */
namespace layerstack
{

using Pixel = uint32_t; // 0xAARRGGBB

/* ---- The order ------------------------------------------------------------
 * A row is one layer at one priority, named by an id. Until the user moves a
 * row the stack follows the hardware order, which changes with the screen
 * mode; after that it keeps the user's order and skips rows the mode lacks. */
struct Order
{
    explicit Order(int row_count) : count(row_count) {}

    int count;
    bool custom = false;
    std::vector<int> ids; // every row id, front first, once custom
    uint32_t hidden = 0;  // one bit per row id
};

bool row_visible(const Order &order, int id);
void set_row_visible(Order &order, int id, bool visible);

/* The rows to list, front first: `hardware` until the user reorders. */
std::vector<int> rows(const Order &order, const std::vector<int> &hardware);

/* Puts row `id` in front of row `before` (-1 for the back). The first move
 * freezes the hardware order as the user's. */
void move_row(Order &order, const std::vector<int> &hardware, int id, int before);

/* One place forward (delta -1) or back (+1) among the listed rows. */
void step_row(Order &order, const std::vector<int> &hardware, int id, int delta);
/* Steps several rows at once: each moves one place unless it is at the end or
 * held up by another of them, so a group stopped at an end closes up. */
void step_rows(Order &order, const std::vector<int> &hardware, const std::vector<int> &ids, int delta);

/* Hardware order, every row shown. */
void reset(Order &order);

/* Reused between refreshes so a 1024x1024 stack doesn't reallocate per frame. */
struct Canvas
{
    std::vector<Pixel> pixels;
    int width = 0;
    int height = 0;

    std::vector<uint32_t> layer[4]; // per-layer map pixels, packed
    std::vector<uint32_t> obj;      // sprite pixels on the visible screen
};

/* ---- SNES ---------------------------------------------------------------- */

enum SnesRow
{
    kBG1Low = 0, kBG1High,
    kBG2Low, kBG2High,
    kBG3Low, kBG3High,
    kBG4Low, kBG4High,
    kOBJ0, kOBJ1, kOBJ2, kOBJ3,
    kSnesRowCount
};

/* The rows `mode` draws, front first, at the depths gfx.cpp gives them:
 * BG3 high jumps to the top in mode 1 when $2105 bit 3 is set, and mode 7
 * has one BG1 row (kBG1Low) plus BG2 high/low when EXTBG ($2133 bit 6) is on.
 * Both bits are read from the PPU. */
std::vector<int> snes_hardware_rows(int mode);
const char *snes_row_name(int id, int mode);

struct SnesParams
{
    int mode = 0;            // the viewer's custom mode, or the live one
    int base_bg = 0;         // whose map, size and scroll the canvas uses
    const Pixel *palette;    // CGRAM, 256 entries
    Pixel background = 0;    // where no shown row has a pixel
};

/* Draws the stack in the base layer's map space: other layers are offset by
 * their scroll relative to it and sprites sit where the visible screen is,
 * all from the registers as they stand now. A base layer the mode lacks
 * falls back to BG1; the one used is returned. */
int render_snes(const SnesParams &params, const Order &order, Canvas &out);

/* ---- Game Boy / Color / Super Game Boy ------------------------------------ */

enum GbRow
{
    kGbBgPriority = 0, // CGB tiles with attribute bit 7
    kGbWindowPriority,
    kGbObjAbove,
    kGbWindow,
    kGbBg,
    kGbObjBehind,      // OAM flag bit 7: behind BG colours 1-3
    kGbRowCount
};

/* DMG: OBJ above, Window, BG, OBJ behind. CGB adds the priority tiles on
 * top, or puts every sprite on top when LCDC bit 0 clears master priority. */
std::vector<int> gb_hardware_rows();
const char *gb_row_name(int id);

struct GbParams
{
    int tile_data = 0;       // 0 = LCDC bit 4, 1 = 0x8000, 2 = 0x8800
    bool key_color0 = false; // colour 0 becomes `background`, as the viewer's key colours do
    Pixel background = 0;    // also where no shown row has a pixel
};

/* Draws the stack in BG map space (256x256). The window opens at WX-7,WY of
 * the screen the map is scrolled to and replaces the BG there, as on
 * hardware; hide both Window rows to see the BG under it. Sprites sit on
 * that screen. Nothing when no Game Boy core is running. */
void render_gb(const GbParams &params, const Order &order, Canvas &out);

/* ---- Profiles -------------------------------------------------------------
 * Named orders (hidden rows included) the user saves and switches between,
 * kept in kProfileFile next to each frontend's config. These only parse and
 * rewrite the file's text, so the ports share one format and do their own I/O. */
constexpr const char *kProfileFile = "layer_profiles.cfg";
enum ProfileSystem { kProfileSnes = 0, kProfileGb, kProfileGbc, kProfileSgb };

/* The GB viewers' profile list for the running game: SGB on an SGB BIOS
 * (Super Game Boy Color too), else GBC for a Color game, else GB. */
int gb_profile_system();

struct Profile
{
    std::string name;
    Order order;
};

/* The system's profiles in `text`, sorted by name. */
std::vector<Profile> parse_profiles(const std::string &text, int system);

/* `text` with profile `name` set to `order`, or removed when `order` is null. */
std::string store_profile(const std::string &text, int system, const std::string &name,
                          const Order *order);

/* The name as stored: trimmed, without line breaks or brackets. Empty is no name. */
std::string profile_name(const std::string &name);

} // namespace layerstack
