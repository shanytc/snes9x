#include "debug_viewer_export.h"
#include "wlocale.h"

#include <commdlg.h>
#include <stdio.h>
#include <tchar.h>
#include <png.h>

#include "../unzip/zip.h"
#include "../snes9x.h"   // S9xMessage
#include "../fscompat.h" // S9xGetDirectory

namespace {

// libpng IO callback: append to a std::vector<uint8>.
void MemWriteCallback(png_structp png_ptr, png_bytep data, png_size_t len) {
    std::vector<uint8> *buf = (std::vector<uint8> *)png_get_io_ptr(png_ptr);
    buf->insert(buf->end(), data, data + len);
}

void MemFlushCallback(png_structp) { /* nothing */ }

// Write w*h BGRA pixels to `destination` via png_ptr. If `destination` is a
// FILE *, png_init_io has already been set up. If via memory, writer is set
// up with png_set_write_fn.
bool WritePngCommon(png_structp png_ptr, png_infop info_ptr,
                    int w, int h, int stridePixels, const uint32 *bgra) {
    if (setjmp(png_jmpbuf(png_ptr))) return false;

    png_set_IHDR(png_ptr, info_ptr, w, h, 8,
                 PNG_COLOR_TYPE_RGB_ALPHA,
                 PNG_INTERLACE_NONE,
                 PNG_COMPRESSION_TYPE_DEFAULT,
                 PNG_FILTER_TYPE_DEFAULT);
    png_set_bgr(png_ptr); // input is BGRA, convert to RGBA internally.
    png_write_info(png_ptr, info_ptr);

    std::vector<png_bytep> rows((size_t)h);
    for (int y = 0; y < h; ++y) {
        rows[y] = (png_bytep)(bgra + (size_t)y * stridePixels);
    }
    png_write_image(png_ptr, rows.data());
    png_write_end(png_ptr, info_ptr);
    return true;
}

} // anonymous namespace

bool WritePngFile(const TCHAR *path, int w, int h, int stridePixels,
                  const uint32 *bgra) {
    if (w <= 0 || h <= 0) return false;
    FILE *fp = _tfopen(path, _T("wb"));
    if (!fp) return false;

    png_structp png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png_ptr) { fclose(fp); return false; }
    png_infop info_ptr = png_create_info_struct(png_ptr);
    if (!info_ptr) {
        png_destroy_write_struct(&png_ptr, NULL);
        fclose(fp);
        return false;
    }

    bool ok = false;
    if (!setjmp(png_jmpbuf(png_ptr))) {
        png_init_io(png_ptr, fp);
        ok = WritePngCommon(png_ptr, info_ptr, w, h, stridePixels, bgra);
    }
    png_destroy_write_struct(&png_ptr, &info_ptr);
    fclose(fp);
    return ok;
}

bool WritePngToMemory(int w, int h, int stridePixels, const uint32 *bgra,
                      std::vector<uint8> &out) {
    out.clear();
    if (w <= 0 || h <= 0) return false;

    png_structp png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png_ptr) return false;
    png_infop info_ptr = png_create_info_struct(png_ptr);
    if (!info_ptr) {
        png_destroy_write_struct(&png_ptr, NULL);
        return false;
    }

    bool ok = false;
    if (!setjmp(png_jmpbuf(png_ptr))) {
        png_set_write_fn(png_ptr, &out, MemWriteCallback, MemFlushCallback);
        ok = WritePngCommon(png_ptr, info_ptr, w, h, stridePixels, bgra);
    }
    png_destroy_write_struct(&png_ptr, &info_ptr);
    return ok;
}

bool WriteZipFile(const TCHAR *path, const std::vector<ZipBlob> &entries) {
    // minizip's zipOpen takes char*; convert TCHAR -> ANSI.
    char pathA[MAX_PATH];
#ifdef UNICODE
    if (!WideCharToMultiByte(CP_ACP, 0, path, -1, pathA, MAX_PATH, NULL, NULL))
        return false;
#else
    strncpy(pathA, path, MAX_PATH - 1);
    pathA[MAX_PATH - 1] = 0;
#endif

    zipFile zf = zipOpen(pathA, APPEND_STATUS_CREATE);
    if (!zf) return false;

    bool ok = true;
    for (const ZipBlob &e : entries) {
        zip_fileinfo zi = {};
        if (zipOpenNewFileInZip(zf, e.name.c_str(), &zi, NULL, 0, NULL, 0,
                                 NULL, Z_DEFLATED, Z_DEFAULT_COMPRESSION) != ZIP_OK) {
            ok = false; break;
        }
        if (!e.data.empty()) {
            if (zipWriteInFileInZip(zf, e.data.data(),
                                     (unsigned int)e.data.size()) != ZIP_OK) {
                zipCloseFileInZip(zf);
                ok = false; break;
            }
        }
        if (zipCloseFileInZip(zf) != ZIP_OK) { ok = false; break; }
    }
    zipClose(zf, NULL);
    return ok;
}

static bool PutImageOnClipboard(HWND owner, int w, int h, int stridePixels, const uint32 *bgra) {
    if (w <= 0 || h <= 0 || !bgra) return false;

    const int stride = (w * 3 + 3) & ~3;   // DIB rows are DWORD-aligned
    HGLOBAL dib = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + (SIZE_T)stride * h);
    BITMAPINFOHEADER *bi = dib ? (BITMAPINFOHEADER *)GlobalLock(dib) : NULL;
    if (!bi) {
        if (dib) GlobalFree(dib);
        return false;
    }
    ZeroMemory(bi, sizeof(*bi));
    bi->biSize        = sizeof(*bi);
    bi->biWidth       = w;
    bi->biHeight      = h;   // bottom-up
    bi->biPlanes      = 1;
    bi->biBitCount    = 24;
    bi->biCompression = BI_RGB;
    bi->biSizeImage   = stride * h;
    uint8 *rows = (uint8 *)(bi + 1);
    for (int y = 0; y < h; y++) {
        const uint32 *s = bgra + (size_t)y * stridePixels;
        uint8 *d = rows + (size_t)(h - 1 - y) * stride;
        for (int x = 0; x < w; x++) {
            *d++ = (uint8)(s[x]);
            *d++ = (uint8)(s[x] >> 8);
            *d++ = (uint8)(s[x] >> 16);
        }
    }
    GlobalUnlock(dib);

    // The same picture as PNG, for apps that keep its transparency.
    HGLOBAL png = NULL;
    std::vector<uint8> bytes;
    if (WritePngToMemory(w, h, stridePixels, bgra, bytes) && !bytes.empty()) {
        png = GlobalAlloc(GMEM_MOVEABLE, bytes.size());
        void *p = png ? GlobalLock(png) : NULL;
        if (p) {
            memcpy(p, bytes.data(), bytes.size());
            GlobalUnlock(png);
        } else if (png) {
            GlobalFree(png);
            png = NULL;
        }
    }

    if (!OpenClipboard(owner)) {
        GlobalFree(dib);
        if (png) GlobalFree(png);
        return false;
    }
    EmptyClipboard();
    const bool ok = SetClipboardData(CF_DIB, dib) != NULL;   // the clipboard owns what it takes
    if (!ok) GlobalFree(dib);
    static const UINT cfPng = RegisterClipboardFormat(_T("PNG"));
    if (png && (!cfPng || !SetClipboardData(cfPng, png))) GlobalFree(png);
    CloseClipboard();
    return ok;
}

bool CopyViewerImage(HWND owner, int w, int h, int stridePixels, const uint32 *bgra,
                     const char *what) {
    const bool ok = PutImageOnClipboard(owner, w, h, stridePixels, bgra);
    if (ok) {
        char msg[96];
        _snprintf(msg, sizeof(msg), "%s copied to the clipboard", what);
        msg[sizeof(msg) - 1] = '\0';
        S9xMessage(S9X_INFO, 0, msg);
    } else {
        MessageBox(owner, _L(_T("Failed to copy to the clipboard")), _L(_T("Copy")), MB_OK | MB_ICONERROR);
    }
    return ok;
}

UINT ViewerCopyMessage() {
    static const UINT msg = RegisterWindowMessage(_T("SuperSnes9xViewerCopyToClipboard"));
    return msg;
}

UINT ViewerSaveMessage() {
    static const UINT msg = RegisterWindowMessage(_T("SuperSnes9xViewerSaveScreenshot"));
    return msg;
}

// The screenshots folder, as a full path.
static void ScreenshotDir(TCHAR *out, int outLen) {
    Utf8ToWide dir(S9xGetDirectory(SCREENSHOT_DIR).c_str());
    if (!GetFullPathName(dir, outLen, out, NULL)) out[0] = 0;
}

// "<dir>\<stem>_NNN<ext>" for the first NNN from 001 with no such file; `name` is
// "<stem><ext>". The file name alone starts at the returned offset.
static int NumberedPath(const TCHAR *dir, const TCHAR *name, TCHAR *out, int outLen) {
    const TCHAR *dot = _tcsrchr(name, _T('.'));
    const int stem = dot ? (int)(dot - name) : (int)_tcslen(name);
    const int at = (int)_tcslen(dir) + 1;
    for (int n = 1; n < 100000; ++n) {
        _sntprintf(out, outLen, _T("%s\\%.*s_%03d%s"), dir, stem, name, n, dot ? dot : _T(""));
        out[outLen - 1] = 0;
        if (GetFileAttributes(out) == INVALID_FILE_ATTRIBUTES) break;
    }
    return at < outLen ? at : 0;
}

int NumberedScreenshotPath(const TCHAR *name, TCHAR *out, int outLen) {
    TCHAR dir[MAX_PATH];
    ScreenshotDir(dir, MAX_PATH);
    return NumberedPath(dir, name, out, outLen);
}

bool SaveViewerImage(HWND owner, int w, int h, int stridePixels, const uint32 *bgra,
                     const TCHAR *name) {
    TCHAR dir[MAX_PATH], path[MAX_PATH];
    ScreenshotDir(dir, MAX_PATH);
    const int at = NumberedPath(dir, name, path, MAX_PATH);
    if (!dir[0] || !WritePngFile(path, w, h, stridePixels, bgra)) {
        MessageBox(owner, _L(_T("Failed to save PNG")), _L(_T("Save screenshot")), MB_OK | MB_ICONERROR);
        return false;
    }
    char msg[MAX_PATH + 16];
    _snprintf(msg, sizeof(msg), "Saved %s", (const char *)WideToUtf8(path + at));
    msg[sizeof(msg) - 1] = '\0';
    S9xMessage(S9X_INFO, 0, msg);
    return true;
}

// Where the last export went: the next one starts there, on the next free number.
static TCHAR s_exportDir[MAX_PATH] = {};

bool ShowSaveDialog(HWND parent, TCHAR *outPath, int outPathLen,
                    const TCHAR *defaultName, const TCHAR *filter,
                    const TCHAR *defaultExt) {
    if (!s_exportDir[0])
        ScreenshotDir(s_exportDir, MAX_PATH);
    outPath[0] = 0;
    if (defaultName) {
        TCHAR full[MAX_PATH];
        const int at = NumberedPath(s_exportDir, defaultName, full, MAX_PATH);
        _tcsncpy(outPath, full + at, outPathLen - 1);
        outPath[outPathLen - 1] = 0;
    }

    OPENFILENAME ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = parent;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile   = outPath;
    ofn.nMaxFile    = outPathLen;
    ofn.lpstrDefExt = defaultExt;
    ofn.lpstrInitialDir = s_exportDir[0] ? s_exportDir : NULL;
    ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST |
                      OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
    if (!GetSaveFileName(&ofn))
        return false;
    if (ofn.nFileOffset > 0 && ofn.nFileOffset < MAX_PATH) {
        _tcsncpy(s_exportDir, outPath, ofn.nFileOffset - 1);
        s_exportDir[ofn.nFileOffset - 1] = 0;
    }
    return true;
}
