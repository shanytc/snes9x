#ifndef WTRANSLATE_INTERNAL_H
#define WTRANSLATE_INTERNAL_H

// Shared between the wtranslate*.cpp files; not for the rest of the port.
// Include it first: std::min/max need windows.h without its macros.

#ifndef NOMINMAX
#define NOMINMAX 1
#endif
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <functional>
#include <string>
#include <vector>
#include "../translate.h"

struct WinTranslateConfig;

namespace WinTr
{

// ---- What can be downloaded (wtranslate_catalog.cpp) ----

struct RemoteFile
{
	const char *url;
	const char *name;      // file name on disk
	uint64 size;
	const char *sha256;    // lower-case hex
};

struct RuntimeInfo
{
	const char *id;        // config value and folder: cpu, vulkan, cuda
	const TCHAR *label;
	bool gpu;
	RemoteFile files[2];   // the build, and CUDA's runtime DLLs
	int file_count;
};

struct ModelInfo
{
	const char *id;
	const TCHAR *name;
	RemoteFile model;
	RemoteFile mmproj;     // the vision part
	int ram_gb;            // to run on the CPU
	int vram_gb;           // to run all of it on a GPU
};

extern const char *const kLlamaBuild;
const std::vector<RuntimeInfo> &Runtimes();   // the ones this Windows can run
const RuntimeInfo *FindRuntime(const char *id);
const std::vector<ModelInfo> &Models();
const ModelInfo *FindModel(const char *id);

std::wstring TranslateDir();                  // <exe dir>\translate
std::wstring RuntimeDir(const RuntimeInfo &r);
std::wstring ServerExe(const RuntimeInfo &r);
std::wstring ModelPath(const ModelInfo &m, bool mmproj);
bool RuntimeInstalled(const RuntimeInfo &r);
bool ModelInstalled(const ModelInfo &m);      // with its vision part
bool ModelFileInstalled(const ModelInfo &m);  // enough to translate text
bool FolderWritable(const std::wstring &dir);

// A translation pack: one language pair's translation model (Opus-MT), not a
// language model. Runs in this process on ONNX Runtime, no llama.cpp.
struct PackInfo
{
	const char *id;          // "ja-en": its folder under translate\packs
	const char *from, *to;   // Opus-MT's language codes
	RemoteFile files[5];     // encoder, decoder, source.spm, vocab.json, config.json
};
enum { PACK_ENCODER, PACK_DECODER, PACK_SPM, PACK_VOCAB, PACK_CONFIG, PACK_FILES };

struct OrtRuntimeInfo
{
	RemoteFile zip;
	const char *dll_in_zip;  // the one file taken from it
	uint32 api_version;      // asked of it (the 32-bit build is older)
};

extern const char *const kPackTranslator;    // cfg.Translator for "translation packs"
const std::vector<PackInfo> &Packs();
const PackInfo *FindPack(const char *id);
const OrtRuntimeInfo *OrtRuntime();          // for this build of the emulator
std::wstring OrtDll();
bool OrtInstalled();
std::wstring PackPath(const PackInfo &p, int file);
bool PackInstalled(const PackInfo &p);
// A File > Language or game language code as Opus-MT names it ("zh_TW" -> "zh").
std::string PackLang(const char *code);
// The packs that take from -> to: one, or two through English; empty if none.
std::vector<const PackInfo *> PackRoute(const std::string &from, const std::string &to);

// ---- Translation packs at work (wtranslate_pack.cpp), worker thread ----

// Each text through the route's packs in turn (sentence by sentence).
bool PackTranslate(const std::vector<const PackInfo *> &route, int threads, const std::vector<std::string> &in,
                   std::vector<std::string> &out, std::wstring &error);
// Lets go of the loaded packs (before one is deleted); any thread.
void PackUnload();

// ---- This computer (wtranslate_catalog.cpp) ----

struct Gpu
{
	std::wstring name;
	uint32 vendor = 0;
	uint64 vram = 0;
};

struct Hardware
{
	std::wstring cpu;
	int cores = 1, threads = 1;
	bool avx2 = false, avx512 = false;
	uint64 ram = 0;
	std::vector<Gpu> gpus;
	bool arm64 = false;
	bool os64 = true;
};

const Hardware &DetectHardware();
const Gpu *BestGpu(const Hardware &hw);
int RecommendPreset(const Hardware &hw);
void ApplyPreset(int preset, WinTranslateConfig &cfg, const Hardware &hw, bool ocr_ready);

// ---- Languages (wtranslate_text.cpp) ----

struct LangInfo
{
	const char *code;           // File > Language code ("" = English)
	const char *english;        // name the model is told
	const wchar_t *ocr_tag;     // Windows OCR language, NULL = none
	const wchar_t *font;        // GDI face for the painted text
	int min_px;                 // smallest readable glyph height
	bool rtl;
	bool cjk;                   // no spaces between words
};

const LangInfo &TargetLanguage();               // File > Language
const LangInfo *FindLanguage(const char *code);
const std::vector<LangInfo> &SourceLanguages(); // what a game can be in
const wchar_t *OcrTagFor(const char *source_code);

// The face text is drawn in when this one is asked for (installed or not).
std::wstring FontFor(const std::wstring &want);
// Glyphs for utf8 in lines at most max_w wide, no anti-aliasing.
bool Rasterize(const std::string &utf8, int px, int max_w, int dx, int dy, bool rtl, int pitch,
               const std::wstring &font, S9xTr::TextMask &out);

std::string ToUtf8(const std::wstring &w);
std::wstring FromUtf8(const std::string &s);
// Drops the spaces Windows OCR puts between CJK characters.
std::string TidyOcrText(const std::string &s, bool cjk);
// Japanese in kana through Windows's Japanese IME, kanji put in; "" when there is none.
std::string KanaToKanji(const std::string &utf8);
bool HasLetters(const std::string &utf8);

// ---- Network, process and files (wtranslate_net.cpp) ----

enum { PHASE_DOWNLOAD, PHASE_VERIFY, PHASE_UNPACK, PHASE_PROBE };
// done/total in bytes; return false to cancel.
typedef std::function<bool(int phase, uint64 done, uint64 total)> Progress;

// Big files come over 4 connections at once; all resume after a stop.
bool Download(const RemoteFile &f, const std::wstring &dest, const Progress &progress, std::wstring &error);

// Where models come from. hf-mirror.com serves the same files (same SHA-256).
enum { SOURCE_FASTEST, SOURCE_HF, SOURCE_HF_MIRROR, SOURCE_COUNT };
// A Hugging Face URL on the chosen server; FASTEST tries each for a few
// seconds. host gets the server used.
std::string ModelUrl(const char *url, int source, std::string &host);
bool Unzip(const std::wstring &zip, const std::wstring &dir, std::wstring &error);

class Server
{
public:
	~Server() { Stop(); }
	// Starts llama-server and waits until the model is loaded.
	bool Start(const std::wstring &exe, const std::wstring &args, const std::wstring &log,
	           const std::function<bool()> &cancelled, std::wstring &error);
	void Stop();
	bool Alive() const;
	const std::wstring &Args() const { return args_; }
	// HTTP to the server; the status code, or 0 when it could not be reached.
	int Request(const char *method, const char *path, const std::string &body,
	            std::string &response, int timeout_ms);
	// Breaks a request in flight (another thread).
	void Abort();

private:
	HANDLE process_ = NULL;
	HANDLE job_ = NULL;
	int port_ = 0;
	std::wstring args_;
	std::atomic<uintptr_t> socket_{ (uintptr_t)~0 };
};

std::string LastLogLines(const std::wstring &log, int lines);

// ---- Windows OCR (wtranslate_ocr.cpp) ----

struct OcrLine
{
	std::string text;                  // utf8, words joined by spaces
	S9xTr::Rect box;                   // in the image handed in
	std::vector<S9xTr::Rect> words;
	std::vector<std::string> word_text;
};

bool OcrAvailable();
// Tags of the installed OCR languages (asked once, on a thread of its own).
std::vector<std::wstring> OcrLanguages(bool refresh = false);
bool OcrHasLanguage(const wchar_t *tag);
// On the worker thread: bgra is w*h*4.
bool OcrRecognize(const uint8 *bgra, int w, int h, const wchar_t *tag,
                  std::vector<OcrLine> &out, std::wstring &error);
// Opens an elevated PowerShell that installs Windows OCR for a language;
// its process handle (the caller closes it), or NULL.
HANDLE OcrInstallLanguage(HWND parent, const wchar_t *tag);

// ---- Pictures ----

std::string PngBase64(const std::vector<uint8> &rgb, int w, int h);

}

#endif
