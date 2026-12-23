/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#include "gb_printout.hpp"

#include "../../sgb/sgb.h"

#include <algorithm>
#include <cstdio>
#include <zlib.h>

namespace gbprintout
{

const Ink kInks[kInkCount] = {
    { "Shades of gray", 0, 0, 0 },
    { "Black and white", 0, 0, 0 },
    { "Green ink", 15, 72, 30 },
    { "Sepia ink", 84, 48, 20 },
    { "Blue ink", 16, 40, 128 },
    { "Red ink", 150, 16, 28 },
};

const char *const kFaultMenu[kFaultCount] = {
    "Error 01: Low batteries",
    "Error 02: Loose cable",
    "Error 03: Paper jam",
    "Error 04: Too hot or too cold",
};

uint8_t level(uint8_t grey, int row, int col, int ink)
{
    static const uint8_t bayer[2][2] = { { 32, 160 }, { 224, 96 } };
    if (grey == SGB::kPrinterFed)
        return 0xFF;
    return ink != kBlackWhite ? grey : grey > bayer[row & 1][col & 1] ? 0xFF : 0;
}

Color shade(int level, int ink)
{
    const Ink &i = kInks[ink];
    auto mix = [&](int c) { return static_cast<uint8_t>(c + (255 - c) * level / 255); };
    return { mix(i.r), mix(i.g), mix(i.b) };
}

bool print_at(const Strip &strip, int row, int &from, int &to)
{
    if (row < 0 || row >= rows(strip) || fed(strip, row))
        return false;
    for (from = row; from > 0 && !fed(strip, from - 1); from--) {}
    for (to = row + 1; to < rows(strip) && !fed(strip, to); to++) {}
    return true;
}

int picture(const Strip &strip, int ink, std::vector<uint32_t> &out)
{
    int first = 0, last = rows(strip);
    while (last > first && fed(strip, last - 1)) last--;
    while (first < last && fed(strip, first)) first++;
    out.clear();
    out.reserve(static_cast<size_t>(last - first) * kWidth);
    for (int y = first; y < last; y++)
        for (int x = 0; x < kWidth; x++)
            out.push_back(argb(shade(level(strip[static_cast<size_t>(y) * kWidth + x], y, x, ink), ink)));
    return last - first;
}

void enlarged(const Strip &strip, int ink, int first, int last, std::vector<uint32_t> &out)
{
    const size_t w = static_cast<size_t>(kWidth) * kDotPixels;
    out.resize(w * (last - first) * kDotPixels);
    uint32_t *line = out.data();
    for (int y = first; y < last; y++)
    {
        for (int x = 0; x < kWidth; x++)
            std::fill_n(line + x * kDotPixels, kDotPixels,
                        argb(shade(level(strip[static_cast<size_t>(y) * kWidth + x], y, x, ink), ink)));
        for (int copy = 1; copy < kDotPixels; copy++)
            std::copy(line, line + w, line + copy * w);
        line += w * kDotPixels;
    }
}

namespace
{

// Rows [first, first + count) for a PDF image, compressed.
bool pdf_image(const std::vector<uint32_t> &pic, int first, int count, bool color, std::string &out)
{
    z_stream z = {};
    if (deflateInit(&z, Z_DEFAULT_COMPRESSION) != Z_OK)
        return false;
    const int          parts = color ? 3 : 1;
    std::vector<Bytef> line(kWidth * kDotPixels * parts), buf(65536);
    int status = Z_OK;
    for (int y = 0; y < count * kDotPixels && status == Z_OK; y++)
    {
        for (int x = 0; x < kWidth * kDotPixels; x++)
        {
            const uint32_t dot = pic[static_cast<size_t>(first + y / kDotPixels) * kWidth + x / kDotPixels];
            for (int part = 0; part < parts; part++)
                line[x * parts + part] = static_cast<Bytef>(dot >> (8 * (parts - 1 - part)));
        }
        z.next_in  = line.data();
        z.avail_in = static_cast<uInt>(line.size());
        const int flush = y == count * kDotPixels - 1 ? Z_FINISH : Z_NO_FLUSH;
        do
        {
            z.next_out  = buf.data();
            z.avail_out = static_cast<uInt>(buf.size());
            status = deflate(&z, flush);
            out.append(reinterpret_cast<const char *>(buf.data()), buf.size() - z.avail_out);
        } while (z.avail_out == 0 && status == Z_OK);
    }
    deflateEnd(&z);
    return status == Z_STREAM_END;
}

// PDF numbers take a point, whatever the locale's printf writes.
std::string number(double v)
{
    const long long n = static_cast<long long>(v * 1000 + 0.5);
    char s[40];
    snprintf(s, sizeof(s), "%lld.%03lld", n / 1000, n % 1000);
    return s;
}

} // namespace

// 38 mm wide with a feed's margin at both ends. One page, unless it outgrows the longest PDF allows.
std::string pdf(const std::vector<uint32_t> &pic, int h, int ink)
{
    const double mm = 72 / 25.4, dot = kDotMm * mm, page_w = 38 * mm, margin = 2.64 * mm;
    const int    most  = static_cast<int>((14400 - 2 * margin) / dot);
    const int    count = (h + most - 1) / most;
    const bool   color = ink > kBlackWhite;

    std::string         out = "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n", kids;
    std::vector<size_t> at;
    auto object = [&](const std::string &body) {
        at.push_back(out.size());
        out += std::to_string(at.size()) + " 0 obj\n" + body + "\nendobj\n";
    };
    object("<< /Type /Catalog /Pages 2 0 R >>");
    for (int p = 0; p < count; p++)
        kids += std::to_string(3 + p * 3) + " 0 R ";
    object("<< /Type /Pages /Kids [ " + kids + "] /Count " + std::to_string(count) + " >>");
    for (int p = 0; p < count; p++)
    {
        const int    first = p * most, n = std::min(most, h - first), id = 3 + p * 3;
        const double w = kWidth * dot, ph = n * dot;
        object("<< /Type /Page /Parent 2 0 R /MediaBox [ 0 0 " + number(page_w) + " " + number(ph + 2 * margin) +
               " ] /Contents " + std::to_string(id + 1) + " 0 R /Resources << /XObject << /Im " +
               std::to_string(id + 2) + " 0 R >> >> >>");
        const std::string draw = "q " + number(w) + " 0 0 " + number(ph) + " " + number((page_w - w) / 2) + " " +
                                 number(margin) + " cm /Im Do Q";
        object("<< /Length " + std::to_string(draw.size()) + " >>\nstream\n" + draw + "\nendstream");
        std::string image;
        if (!pdf_image(pic, first, n, color, image))
            return "";
        object("<< /Type /XObject /Subtype /Image /Width " + std::to_string(kWidth * kDotPixels) + " /Height " +
               std::to_string(n * kDotPixels) + " /ColorSpace /" + (color ? "DeviceRGB" : "DeviceGray") +
               " /BitsPerComponent 8 /Filter /FlateDecode /Length " + std::to_string(image.size()) +
               " >>\nstream\n" + image + "\nendstream");
    }
    const size_t xref = out.size();
    out += "xref\n0 " + std::to_string(at.size() + 1) + "\n0000000000 65535 f \n";
    for (size_t offset : at)
    {
        char s[32];
        snprintf(s, sizeof(s), "%010u 00000 n \n", static_cast<unsigned>(offset));
        out += s;
    }
    out += "trailer\n<< /Size " + std::to_string(at.size() + 1) + " /Root 1 0 R >>\nstartxref\n" +
           std::to_string(xref) + "\n%%EOF\n";
    return out;
}

std::vector<Page> pages(const Strip &strip, int most)
{
    std::vector<Page> out;
    const int total = rows(strip);
    most = std::max(1, most);
    for (int first = 0; first < total;)
    {
        if (fed(strip, first))
        {
            first++;
            continue;
        }
        int last = std::min(total, first + most);
        if (last < total)
            for (int row = last; row > first; row--)
                if (fed(strip, row))
                {
                    last = row;
                    break;
                }
        const int next = last;
        while (fed(strip, last - 1))
            last--;
        out.push_back({ first, last });
        first = next;
    }
    return out;
}

double dot_size(double page_width, double dpi_x, int zoom)
{
    return std::min(kDotMm / 25.4 * zoom * dpi_x, page_width / kWidth);
}

void Paper::open()
{
    update(true);
    skip();
    cuts = S9xSGBPrinterCuts();
}

bool Paper::update(bool force)
{
    const unsigned now = S9xSGBPrinterPaperRevision();
    if (!force && now == revision && S9xSGBPrinterPaperRows() == rows())
        return false;
    revision = now;
    S9xSGBPrinterPaperCopy(strip);
    // Torn off, taken back by a loaded state, or cut for length: the mark moves along.
    const unsigned cut = S9xSGBPrinterPaperTrimmed();
    sent    = std::min(std::max(0, sent - static_cast<int>(cut - trimmed)), rows());
    trimmed = cut;
    waited  = 0;
    return true;
}

// A print is over once the paper is fed out behind it. Games print tall pictures in
// parts with no feed between them; one that never feeds goes after 30 seconds.
bool Paper::finished(Strip &print, bool paused)
{
    if (cuts != S9xSGBPrinterCuts())
    {
        // A print stopped half way is spoiled: it stays on the paper only.
        cuts = S9xSGBPrinterCuts();
        skip();
    }
    if (sent >= rows() || S9xSGBPrinterPrinting())
        return false;
    if (!fed(strip, rows() - 1) && (paused || ++waited < 30000 / kTickMs))
        return false;
    print.assign(strip.begin() + static_cast<ptrdiff_t>(sent) * kWidth, strip.end());
    skip();
    return true;
}

int Paper::millimeters() const
{
    return static_cast<int>(rows() * kDotMm + 0.5);
}

State state(bool gb_running)
{
    if (!gb_running)
        return { "Waiting for a Game Boy game.", false, false };
    if (!S9xSGBBarcodeBoyHasPort())
        return { "The Super Game Boy (SGB1) has no link port.", false, false };
    if (S9xSGBLinkIsEnabled() || S9xSGBSplitActive())
        return { "A Game Boy Link session holds the link port.", false, false };
    if (!S9xSGBPrinterPower())
        return { "The printer is switched off.", false, false };
    switch (S9xSGBPrinterGetFault())
    {
    case SGB::kFaultBattery:     return { "Error 01: the batteries are low.", false, false };
    case SGB::kFaultCable:       return { "Error 02: the cable is loose.", false, false };
    case SGB::kFaultJam:         return { "Error 03: the paper is jammed.", false, false };
    case SGB::kFaultTemperature: return { "Error 04: it is too hot or too cold.", false, false };
    }
    if (S9xSGBPrinterPrinting())
        return { "Printing...", true, false };
    return { "Ready. Print from the game.", false, true };
}

} // namespace gbprintout
