// Video > Translate on win32: the worker that reads a snapshot (Windows OCR or
// a vision model through llama-server), translates what it found, keeps the
// per-game cache, and hands translate.cpp finished blocks to paint.

#include "wtranslate_internal.h"
#include "wtranslate.h"
#include "wsnes9x.h"
#include "wlocale.h"
#include "win32_display.h"
#include "../snes9x.h"
#include "../display.h"
#include "../memmap.h"
#include "../gfx.h"
#include "../sgb/sgb.h"
#include "../sgb/gb_crc32.h"
#include "../textscan.h"
#include "../apu/apu.h"
#include "../movie.h"
#include "../snapshot.h"
#include "../cpuexec.h"
#include "win32_sound.h"
#include <commctrl.h>
#ifdef LUA_SUPPORT
#include "../lua/lua_hooks.h"
#endif

#include <condition_variable>
#include <deque>
#include <math.h>
#include <mutex>
#include <set>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wctype.h>
#include <thread>
#include <unordered_map>
#include <unordered_set>

WinTranslateConfig TranslateCfg;

namespace WinTr
{
// Controller entry points the settings dialog uses.
void TestNow();
uint32 ReportSerial();
std::wstring Report();
void ClearGameCache();
bool ServerBusyWith(const char *runtime, const char *model);
bool PacksReady(const WinTranslateConfig &cfg);
void ScanGame();
bool ScanBusy();
int ScanProgress();
void ScanCancel();
std::wstring ScanStatus();
}

namespace
{
using namespace WinTr;

enum
{
	TRN_RESULTS = 1,
	TRN_PAUSE,
	TRN_STATUS,
	TRN_DISABLE,
	TRN_SCAN_DONE   // Scan Game finished: the game goes on
};

enum
{
	ST_STARTING,
	ST_READY,
	ST_NEED_DOWNLOAD,
	ST_NEED_64BIT,
	ST_NO_OCR,
	ST_ERROR,
	ST_TRANSLATING,
	ST_VERTICAL_NEEDS_VISION,
	ST_SCAN   // Scan Game's progress, worded already
};

// ---- A little JSON: enough for llama-server's replies. ----

struct JValue
{
	enum Type { Null, Bool, Num, Str, Arr, Obj } t = Null;
	bool b = false;
	double n = 0;
	std::string s;
	std::vector<JValue> a;
	std::vector<std::pair<std::string, JValue>> o;

	const JValue *Get(const char *k) const
	{
		if (t != Obj)
			return NULL;
		for (auto &kv : o)
			if (kv.first == k)
				return &kv.second;
		return NULL;
	}
	std::string Str_() const { return t == Str ? s : std::string(); }
};

class JParser
{
public:
	JParser(const char *b, const char *e) : p(b), end(e) {}
	bool Value(JValue &v, int depth = 0)
	{
		if (depth > 64)
			return false;
		Ws();
		if (p >= end)
			return false;
		const char c = *p;
		if (c == '{')
		{
			p++;
			v.t = JValue::Obj;
			Ws();
			if (p < end && *p == '}')
			{
				p++;
				return true;
			}
			for (;;)
			{
				Ws();
				std::string k;
				if (!String(k))
					return false;
				Ws();
				if (p >= end || *p != ':')
					return false;
				p++;
				JValue x;
				if (!Value(x, depth + 1))
					return false;
				v.o.emplace_back(std::move(k), std::move(x));
				Ws();
				if (p < end && *p == ',')
				{
					p++;
					continue;
				}
				if (p < end && *p == '}')
				{
					p++;
					return true;
				}
				return false;
			}
		}
		if (c == '[')
		{
			p++;
			v.t = JValue::Arr;
			Ws();
			if (p < end && *p == ']')
			{
				p++;
				return true;
			}
			for (;;)
			{
				JValue x;
				if (!Value(x, depth + 1))
					return false;
				v.a.push_back(std::move(x));
				Ws();
				if (p < end && *p == ',')
				{
					p++;
					continue;
				}
				if (p < end && *p == ']')
				{
					p++;
					return true;
				}
				return false;
			}
		}
		if (c == '"')
		{
			v.t = JValue::Str;
			return String(v.s);
		}
		if (end - p >= 4 && !strncmp(p, "true", 4))
		{
			p += 4;
			v.t = JValue::Bool;
			v.b = true;
			return true;
		}
		if (end - p >= 5 && !strncmp(p, "false", 5))
		{
			p += 5;
			v.t = JValue::Bool;
			return true;
		}
		if (end - p >= 4 && !strncmp(p, "null", 4))
		{
			p += 4;
			return true;
		}
		char *num_end = NULL;
		std::string tmp(p, std::min<size_t>(end - p, 64));
		v.n = strtod(tmp.c_str(), &num_end);
		if (num_end == tmp.c_str())
			return false;
		p += num_end - tmp.c_str();
		v.t = JValue::Num;
		return true;
	}

private:
	void Ws()
	{
		while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r'))
			p++;
	}
	unsigned Hex4()
	{
		unsigned v = 0;
		for (int i = 0; i < 4 && p < end; i++, p++)
		{
			const char c = *p;
			v = v * 16 + ((c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : 0);
		}
		return v;
	}
	static void Utf8(std::string &out, unsigned cp)
	{
		if (cp < 0x80)
			out += (char)cp;
		else if (cp < 0x800)
		{
			out += (char)(0xC0 | (cp >> 6));
			out += (char)(0x80 | (cp & 63));
		}
		else if (cp < 0x10000)
		{
			out += (char)(0xE0 | (cp >> 12));
			out += (char)(0x80 | ((cp >> 6) & 63));
			out += (char)(0x80 | (cp & 63));
		}
		else
		{
			out += (char)(0xF0 | (cp >> 18));
			out += (char)(0x80 | ((cp >> 12) & 63));
			out += (char)(0x80 | ((cp >> 6) & 63));
			out += (char)(0x80 | (cp & 63));
		}
	}
	bool String(std::string &out)
	{
		if (p >= end || *p != '"')
			return false;
		p++;
		while (p < end && *p != '"')
		{
			if (*p != '\\')
			{
				out += *p++;
				continue;
			}
			p++;
			if (p >= end)
				return false;
			const char c = *p++;
			switch (c)
			{
			case 'n': out += '\n'; break;
			case 't': out += '\t'; break;
			case 'r': out += '\r'; break;
			case 'b': out += '\b'; break;
			case 'f': out += '\f'; break;
			case 'u':
			{
				unsigned cp = Hex4();
				if (cp >= 0xD800 && cp <= 0xDBFF && end - p >= 6 && p[0] == '\\' && p[1] == 'u')
				{
					p += 2;
					const unsigned lo = Hex4();
					cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
				}
				Utf8(out, cp);
				break;
			}
			default: out += c; break;
			}
		}
		if (p >= end)
			return false;
		p++;
		return true;
	}

	const char *p, *end;
};

bool JParse(const std::string &text, JValue &out)
{
	// Models sometimes wrap the JSON in prose or a code fence.
	const size_t start = text.find_first_of("{[");
	if (start == std::string::npos)
		return false;
	JParser parser(text.data() + start, text.data() + text.size());
	return parser.Value(out);
}

// Bytes of a UTF-8 sequence starting at s[i], or 0 if it is ill-formed.
static size_t Utf8Len(const std::string &s, size_t i)
{
	const unsigned char c = (unsigned char)s[i];
	size_t n;
	if (c < 0x80)
		return 1;
	else if (c >= 0xC2 && c <= 0xDF)
		n = 2;
	else if (c >= 0xE0 && c <= 0xEF)
		n = 3;
	else if (c >= 0xF0 && c <= 0xF4)
		n = 4;
	else
		return 0;
	if (i + n > s.size())
		return 0;
	for (size_t k = 1; k < n; k++)
		if (((unsigned char)s[i + k] & 0xC0) != 0x80)
			return 0;
	const unsigned char c1 = (unsigned char)s[i + 1];
	if ((c == 0xE0 && c1 < 0xA0) || (c == 0xED && c1 > 0x9F) || (c == 0xF0 && c1 < 0x90) || (c == 0xF4 && c1 > 0x8F))
		return 0;   // overlong, a surrogate, or past U+10FFFF
	return n;
}

// llama-server refuses a request with ill-formed UTF-8 anywhere in it.
std::string JQuote(const std::string &s)
{
	std::string out = "\"";
	for (size_t i = 0; i < s.size(); i++)
	{
		const unsigned char c = (unsigned char)s[i];
		if (c >= 0x80)
		{
			const size_t n = Utf8Len(s, i);
			if (n == 0)
				out += "\xEF\xBF\xBD";   // U+FFFD
			else
			{
				out.append(s, i, n);
				i += n - 1;
			}
			continue;
		}
		switch (c)
		{
		case '"': out += "\\\""; break;
		case '\\': out += "\\\\"; break;
		case '\n': out += "\\n"; break;
		case '\r': out += "\\r"; break;
		case '\t': out += "\\t"; break;
		default:
			if (c < 0x20)
			{
				char buf[8];
				snprintf(buf, sizeof(buf), "\\u%04x", c);
				out += buf;
			}
			else
				out += (char)c;
		}
	}
	return out + "\"";
}

// ---- The per-game cache: translate/cache/<crc>_<language>.tsv ----

struct PixelEntry
{
	int fw, fh;
	S9xTr::Rect r;
	uint64 hash;
	int line_h;
	std::string translation, source;
};

std::string Escape(const std::string &s)
{
	std::string out;
	for (char c : s)
	{
		if (c == '\\')
			out += "\\\\";
		else if (c == '\t')
			out += "\\t";
		else if (c == '\n')
			out += "\\n";
		else if (c != '\r')
			out += c;
	}
	return out;
}

std::string Unescape(const std::string &s)
{
	std::string out;
	for (size_t i = 0; i < s.size(); i++)
	{
		if (s[i] == '\\' && i + 1 < s.size())
		{
			const char c = s[++i];
			out += c == 't' ? '\t' : c == 'n' ? '\n' : c;
		}
		else
			out += s[i];
	}
	return out;
}

std::vector<std::string> SplitTabs(const std::string &line)
{
	std::vector<std::string> f;
	size_t start = 0;
	for (;;)
	{
		size_t t = line.find('\t', start);
		f.push_back(line.substr(start, t == std::string::npos ? std::string::npos : t - start));
		if (t == std::string::npos)
			break;
		start = t + 1;
	}
	return f;
}

class Cache
{
public:
	void Load(const std::string &game, const std::string &lang)
	{
		if (game == game_ && lang == lang_)
			return;
		game_ = game;
		lang_ = lang;
		text.clear();
		pixels.clear();
		path_.clear();
		if (game.empty())
			return;
		const std::wstring dir = TranslateDir() + L"\\cache";
		CreateDirectoryW(TranslateDir().c_str(), NULL);
		CreateDirectoryW(dir.c_str(), NULL);
		path_ = dir + L"\\" + FromUtf8(game + "_" + lang) + L".tsv";

		FILE *f = _wfopen(path_.c_str(), L"rb");
		if (!f)
			return;
		std::string line;
		char buf[4096];
		while (fgets(buf, sizeof(buf), f))
		{
			line += buf;
			if (line.empty() || line.back() != '\n')
				continue;
			line.pop_back();
			std::vector<std::string> fl = SplitTabs(line);
			if (fl.size() == 3 && fl[0] == "T")
				text[Unescape(fl[1])] = Unescape(fl[2]);
			else if (fl.size() == 11 && fl[0] == "P")
			{
				PixelEntry e;
				e.fw = atoi(fl[1].c_str());
				e.fh = atoi(fl[2].c_str());
				e.r = { atoi(fl[3].c_str()), atoi(fl[4].c_str()), atoi(fl[5].c_str()), atoi(fl[6].c_str()) };
				e.hash = _strtoui64(fl[7].c_str(), NULL, 16);
				e.line_h = atoi(fl[8].c_str());
				e.translation = Unescape(fl[9]);
				e.source = Unescape(fl[10]);
				pixels.push_back(e);
			}
			line.clear();
		}
		fclose(f);
	}

	void AddText(const std::string &src, const std::string &tr)
	{
		auto it = text.find(src);
		if (it != text.end() && it->second == tr)
			return;
		text[src] = tr;
		Append("T\t" + Escape(src) + "\t" + Escape(tr) + "\n");
	}

	void AddPixel(const PixelEntry &e)
	{
		for (const PixelEntry &p : pixels)
			if (p.fw == e.fw && p.fh == e.fh && p.hash == e.hash && p.r.x == e.r.x && p.r.y == e.r.y && p.r.w == e.r.w && p.r.h == e.r.h)
				return;
		pixels.push_back(e);
		char head[160];
		snprintf(head, sizeof(head), "P\t%d\t%d\t%d\t%d\t%d\t%d\t%016llx\t%d\t", e.fw, e.fh, e.r.x, e.r.y, e.r.w, e.r.h,
		         (unsigned long long)e.hash, e.line_h);
		Append(head + Escape(e.translation) + "\t" + Escape(e.source) + "\n");
	}

	void Wipe()
	{
		text.clear();
		pixels.clear();
		if (!path_.empty())
			DeleteFileW(path_.c_str());
	}

	void Forget()
	{
		game_.clear();
		lang_.clear();
	}

	std::unordered_map<std::string, std::string> text;
	std::vector<PixelEntry> pixels;

private:
	void Append(const std::string &line)
	{
		if (path_.empty())
			return;
		FILE *f = _wfopen(path_.c_str(), L"ab");
		if (!f)
			return;
		fwrite(line.data(), 1, line.size(), f);
		fclose(f);
	}

	std::string game_, lang_;
	std::wstring path_;
};

// ---- What the worker needs to know, copied under the lock. ----

struct WorkerConfig
{
	WinTranslateConfig cfg;
	LangInfo target;
	std::string source_code;
	std::string game_key, title;
};

struct Status
{
	int id;
	std::wstring detail;
};

// The last scan, for the settings dialog's Test (worded on the UI thread).
struct ReportLine
{
	std::string source, translation;
	bool unchanged;
	bool missing = false;   // read, but no translation came back
};

struct ReportData
{
	double read_ms = 0, model_ms = 0, total_ms = 0;
	std::vector<ReportLine> lines;
	std::wstring error;
	int font_lines = 0;   // read from the game's learned font
};

std::mutex g_lock;
std::condition_variable g_cv;
std::thread *g_thread = NULL;   // left to the OS if never joined
std::atomic<bool> g_quit{ false };
std::atomic<bool> g_want_server{ false };
std::atomic<bool> g_busy{ false };
std::atomic<uint32> g_generation{ 1 };
bool g_wake_server = false;     // the server's settings may have changed
// Every new text is kept for reading, newest first: what is on screen now
// never waits behind older work, and text gone before its turn still gets
// read (into the game's cache) once the newer is done.
struct Job
{
	S9xTr::Snapshot snap;
	uint32 gen;   // the generation it was taken in
	uint64 seq;   // in the order taken
};
std::deque<Job> g_jobs;
uint64 g_job_seq = 0;
const size_t kMaxJobs = 16;
bool g_wipe_cache = false;
WorkerConfig g_wcfg;
std::deque<Status> g_status;
ReportData g_report;
uint32 g_report_serial = 0;
std::atomic<uint32> g_config_version{ 0 };
std::wstring g_failed_args, g_failed_args2;   // don't restart a server that just failed

Server g_server;    // the reading model (and the translator when it's the same)
Server g_server2;   // a separate translating model

// Which models run: OCR reads with one text model translating; a vision model
// reads, and translates too unless another model is set to.
struct Plan
{
	const ModelInfo *reader = NULL, *translator = NULL;
	bool vision = false, split = false;
	bool packs = false;   // translation packs translate; Windows OCR + packs run no llama.cpp
};

Plan MakePlan(const WinTranslateConfig &cfg)
{
	Plan p;
	p.vision = cfg.Reader != TR_READER_OCR;
	p.packs = !strcmp(cfg.Translator, kPackTranslator);
	const ModelInfo *m = FindModel(cfg.Model);
	const ModelInfo *t = cfg.Translator[0] && !p.packs ? FindModel(cfg.Translator) : NULL;
	if (!p.vision)
		p.reader = p.packs ? NULL : t ? t : m;
	else
	{
		p.reader = m;
		p.split = t && t != m;
		p.translator = p.split ? t : NULL;
	}
	return p;
}

void PostNotify(WPARAM what, LPARAM arg = 0)
{
	if (GUI.hWnd)
		PostMessage(GUI.hWnd, WM_TRANSLATE_NOTIFY, what, arg);
}

void PostStatus(int id, const std::wstring &detail = std::wstring())
{
	{
		std::lock_guard<std::mutex> lock(g_lock);
		g_status.push_back({ id, detail });
		while (g_status.size() > 8)
			g_status.pop_front();
	}
	PostNotify(TRN_STATUS);
}

void SetReport(ReportData &&r)
{
	std::lock_guard<std::mutex> lock(g_lock);
	g_report = std::move(r);
	g_report_serial++;
}

std::string CurrentGameKey(std::string &title)
{
	title.clear();
	if (Settings.StopEmulation)
		return std::string();
	char key[16];
	const unsigned char *rom = NULL;
	size_t size = 0;
	if ((Settings.SuperGameBoy || Settings.SGB_BIOSModeActive) && S9xSGBGetROMBytes(&rom, &size) && rom && size > 0x150)
	{
		snprintf(key, sizeof(key), "%08X", SGB::Crc32(rom, size));
		for (int i = 0x134; i < 0x144 && rom[i]; i++)
			if (rom[i] >= 0x20 && rom[i] < 0x7F)
				title += (char)rom[i];
		return key;
	}
	snprintf(key, sizeof(key), "%08X", Memory.ROMCRC32);
	// The header's name is JIS X 0201 or Shift-JIS (ﾔｺｳﾁｭｳ), not UTF-8.
	std::string raw;
	for (const char *p = Memory.ROMName; *p; p++)
		if ((unsigned char)*p >= 0x20 && *p != 0x7F)
			raw += *p;
	while (!raw.empty() && raw.back() == ' ')
		raw.pop_back();
	const int n = raw.empty() ? 0 : MultiByteToWideChar(932, 0, raw.data(), (int)raw.size(), NULL, 0);
	if (n > 0)
	{
		std::wstring w(n, 0);
		MultiByteToWideChar(932, 0, raw.data(), (int)raw.size(), &w[0], n);
		title = ToUtf8(w);
	}
	return key;
}

WorkerConfig MakeWorkerConfig()
{
	WorkerConfig wc;
	wc.cfg = TranslateCfg;
	wc.target = TargetLanguage();
	wc.source_code = TranslateCfg.Source;
	wc.game_key = CurrentGameKey(wc.title);
	return wc;
}

void PushConfig(bool server_too)
{
	WorkerConfig wc = MakeWorkerConfig();
	std::lock_guard<std::mutex> lock(g_lock);
	g_wcfg = wc;
	if (server_too)
	{
		g_wake_server = true;
		g_failed_args.clear();
		g_failed_args2.clear();
		g_config_version++;
	}
	g_cv.notify_all();
}

std::wstring BuildArgs(const WorkerConfig &wc, const RuntimeInfo &rt, const ModelInfo &m, bool vision, bool two_servers)
{
	const Hardware &hw = DetectHardware();
	int threads = wc.cfg.Threads;
	if (threads <= 0)
		threads = rt.gpu ? std::min(4, std::max(1, hw.cores - 1)) : std::max(1, hw.cores - 1);   // a core stays the emulator's
	if (two_servers && !rt.gpu)
		threads = std::max(1, threads / 2);   // two models share the CPU

	std::wstring a = L"-m \"" + ModelPath(m, false) + L"\"";
	if (vision)
		a += L" --mmproj \"" + ModelPath(m, true) + L"\"";
	a += L" -c " + std::to_wstring(vision ? 8192 : 4096);
	a += L" -np 1 -t " + std::to_wstring(threads);
	a += L" --jinja --no-webui --reasoning-budget 0";
	if (rt.gpu && wc.cfg.GpuLayers != TR_GPU_LAYERS_AUTO)
		a += L" -ngl " + std::to_wstring(std::max(0, wc.cfg.GpuLayers));
	return a;
}

bool EnsureServer(const WorkerConfig &wc)
{
	// Windows OCR reads and packs translate: nothing to run.
	if (MakePlan(wc.cfg).packs && !MakePlan(wc.cfg).reader)
	{
		g_server.Stop();
		g_server2.Stop();
		return true;
	}
	if (!DetectHardware().os64)
	{
		PostStatus(ST_NEED_64BIT);
		PostNotify(TRN_DISABLE);
		return false;
	}
	const RuntimeInfo *rt = FindRuntime(wc.cfg.Runtime);
	const Plan plan = MakePlan(wc.cfg);
	auto have = [](const ModelInfo *m, bool vision) { return m && (vision ? ModelInstalled(*m) : ModelFileInstalled(*m)); };
	if (!rt || !RuntimeInstalled(*rt) || !have(plan.reader, plan.vision) || (plan.split && !have(plan.translator, false)))
	{
		PostStatus(ST_NEED_DOWNLOAD);
		PostNotify(TRN_DISABLE);
		return false;
	}

	bool started = false;
	auto start_one = [&](Server &srv, const std::wstring &args, const wchar_t *log, std::wstring &failed) {
		if (srv.Alive() && srv.Args() == args)
			return true;
		{
			std::lock_guard<std::mutex> lock(g_lock);
			if (failed == args)
				return false;
		}
		PostStatus(ST_STARTING);
		started = true;
		std::wstring err;
		const uint32 version = g_config_version.load();
		const bool ok = srv.Start(ServerExe(*rt), args, TranslateDir() + L"\\" + log,
		                          [version] { return g_quit.load() || !g_want_server.load() || g_config_version.load() != version; },
		                          err);
		if (!ok && !err.empty())   // empty: cancelled, not failed
		{
			{
				std::lock_guard<std::mutex> lock(g_lock);
				failed = args;
			}
			PostStatus(ST_ERROR, err);
			PostNotify(TRN_DISABLE);
		}
		return ok;
	};
	if (!start_one(g_server, BuildArgs(wc, *rt, *plan.reader, plan.vision, plan.split), L"llama-server.log", g_failed_args))
		return false;
	if (plan.split)
	{
		if (!start_one(g_server2, BuildArgs(wc, *rt, *plan.translator, false, true), L"llama-server-translate.log", g_failed_args2))
			return false;
	}
	else
		g_server2.Stop();
	if (started)
		PostStatus(ST_READY);
	return true;
}

// ---- Reading ----

struct Block
{
	S9xTr::Rect rect;          // frame coords
	int line_h = 0;
	std::string source;
	std::string ocr_text;      // what Windows OCR made of it (cache key)
	std::string translation;
	bool done = false;
	int box = -1;              // the text box it is in (FindTextBoxes)
	bool list = false;         // a menu: source/translation are its items, a line each
	bool vertical = false;     // written top to bottom
	bool from_glyphs = false;  // read from the game's learned font
	bool from_scan = false;    // Scan Game's page: the text came from the ROM
	bool new_page = false;     // the reader's page going up the first time (unchanged since the last look or not)
	int scan_page = -1;        // which one
	std::vector<std::string> scan_values;   // names, numbers the game printed into its {1}, {2}
	std::vector<S9xTr::Rect> line_rects;   // what OCR saw, line by line
	std::vector<std::string> line_texts;
};

struct LineInfo
{
	S9xTr::Rect r;
	std::string text;
};

int Median(std::vector<int> v)
{
	if (v.empty())
		return 0;
	std::sort(v.begin(), v.end());
	return v[v.size() / 2];
}

// Nearest-neighbour enlargement of part of the snapshot, logical-pixel square.
void Enlarge(const S9xTr::Snapshot &s, const S9xTr::Rect &r, int scale, bool bgra, std::vector<uint8> &out, int &w, int &h)
{
	const int dx = s.geo.dx, dy = s.geo.dy;
	w = r.w * scale / dx;
	h = r.h * scale / dy;
	const int bpp = bgra ? 4 : 3;
	out.resize((size_t)w * h * bpp);
	for (int oy = 0; oy < h; oy++)
	{
		const int fy = r.y + oy * dy / scale;
		uint8 *row = &out[(size_t)oy * w * bpp];
		for (int ox = 0; ox < w; ox++)
		{
			const uint16 c = s.At(r.x + ox * dx / scale, fy);
			const uint8 r5 = c >> 11, g6 = (c >> 5) & 63, b5 = c & 31;
			const uint8 R = (r5 << 3) | (r5 >> 2), G = (g6 << 2) | (g6 >> 4), B = (b5 << 3) | (b5 >> 2);
			uint8 *p = row + ox * bpp;
			if (bgra)
			{
				p[0] = B;
				p[1] = G;
				p[2] = R;
				p[3] = 255;
			}
			else
			{
				p[0] = R;
				p[1] = G;
				p[2] = B;
			}
		}
	}
}

bool IsSymbolWord(const std::string &w)
{
	const std::wstring s = FromUtf8(w);
	for (wchar_t c : s)
		if (iswalnum(c) || (c >= 0x3040 && c <= 0x30FF) || (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7AF))
			return false;
	return true;
}

std::vector<Block> GroupLines(std::vector<LineInfo> lines)
{
	std::sort(lines.begin(), lines.end(), [](const LineInfo &a, const LineInfo &b) {
		return a.r.y != b.r.y ? a.r.y < b.r.y : a.r.x < b.r.x;
	});
	struct Group
	{
		S9xTr::Rect rect;
		std::vector<int> heights;
		std::vector<std::string> texts;
		std::vector<S9xTr::Rect> rects;
	};
	std::vector<Group> groups;
	for (const LineInfo &l : lines)
	{
		Group *into = NULL;
		for (Group &g : groups)
		{
			const int lh = std::max(Median(g.heights), l.r.h);
			const int gap = l.r.y - g.rect.Bottom();
			const bool below = gap >= -lh / 2 && gap <= lh;
			const bool aligned = abs(l.r.x - g.rect.x) <= 2 * lh || (l.r.x >= g.rect.x && l.r.x < g.rect.Right());
			if (below && aligned)
			{
				into = &g;
				break;
			}
		}
		if (!into)
		{
			groups.push_back(Group());
			into = &groups.back();
		}
		into->rect = into->rect.Union(l.r);
		into->heights.push_back(l.r.h);
		into->texts.push_back(l.text);
		into->rects.push_back(l.r);
	}
	std::vector<Block> blocks;
	for (const Group &g : groups)
	{
		Block b;
		b.rect = g.rect;
		b.line_h = Median(g.heights);
		for (size_t i = 0; i < g.texts.size(); i++)
			b.source += (i ? "\n" : "") + g.texts[i];
		b.ocr_text = b.source;
		b.line_rects = g.rects;
		b.line_texts = g.texts;
		blocks.push_back(b);
	}
	return blocks;
}

// One string per item, a line each.
std::string JoinLines(const std::vector<std::string> &v)
{
	std::string out;
	for (size_t i = 0; i < v.size(); i++)
		out += (i ? "\n" : "") + v[i];
	return out;
}

std::vector<std::string> SplitLines(const std::string &s)
{
	std::vector<std::string> out;
	size_t from = 0;
	for (;;)
	{
		const size_t nl = s.find('\n', from);
		out.push_back(s.substr(from, nl == std::string::npos ? std::string::npos : nl - from));
		if (nl == std::string::npos)
			break;
		from = nl + 1;
	}
	return out;
}

// Text with no spaces between words (Japanese, Chinese). Auto counts too: TidyOcrText
// only drops spaces next to such characters, so English and Korean keep theirs.
bool SourceIsCjk(const WorkerConfig &wc)
{
	const LangInfo *l = wc.source_code.empty() ? NULL : FindLanguage(wc.source_code.c_str());
	return l ? l->cjk : true;
}

// Windows OCR over the whole picture; lines split at wide gaps (menu columns).
bool ReadWithOcr(const S9xTr::Snapshot &s, const WorkerConfig &wc, std::vector<Block> &blocks, double &ms)
{
	const wchar_t *tag = OcrTagFor(wc.source_code.c_str());
	if (!tag || !OcrHasLanguage(tag))
	{
		PostStatus(ST_NO_OCR);
		return false;
	}
	const S9xTr::Rect &crop = s.geo.crop;
	const int scale = (crop.w / s.geo.dx) <= 160 ? 4 : 3;
	std::vector<uint8> img;
	int iw, ih;
	Enlarge(s, crop, scale, true, img, iw, ih);

	const ULONGLONG t0 = GetTickCount64();
	std::vector<OcrLine> lines;
	std::wstring err;
	if (!OcrRecognize(img.data(), iw, ih, tag, lines, err))
	{
		PostStatus(ST_ERROR, err);
		return false;
	}
	ms = (double)(GetTickCount64() - t0);

	const bool cjk = SourceIsCjk(wc);
	auto to_frame = [&](const S9xTr::Rect &r) {
		S9xTr::Rect f;
		f.x = crop.x + r.x * s.geo.dx / scale;
		f.y = crop.y + r.y * s.geo.dy / scale;
		const int x1 = crop.x + (r.Right() * s.geo.dx + scale - 1) / scale;
		const int y1 = crop.y + (r.Bottom() * s.geo.dy + scale - 1) / scale;
		f.w = x1 - f.x;
		f.h = y1 - f.y;
		return f.Intersect(crop);
	};

	std::vector<LineInfo> found;
	for (const OcrLine &ol : lines)
	{
		// A gap of 3/4 of the line's height is the game's own space (・ or 、 leave less);
		// it goes in as a wide space, which TidyOcrText keeps next to CJK text.
		const int line_h = std::max(1, to_frame(ol.box).h / std::max(1, s.geo.dy));
		LineInfo cur;
		int last_right = -1;
		auto flush = [&]() {
			cur.text = TidyOcrText(cur.text, cjk);
			if (!cur.r.Empty() && HasLetters(cur.text))
				found.push_back(cur);
			cur = LineInfo();
		};
		for (size_t i = 0; i < ol.words.size(); i++)
		{
			// The ▼ waiting for a button is not part of the text.
			if (IsSymbolWord(ol.word_text[i]))
				continue;
			const S9xTr::Rect wr = to_frame(ol.words[i]);
			if (last_right >= 0 && wr.x - last_right > std::max(wr.h, 4) * 2)
				flush();
			const bool gap = last_right >= 0 && 4 * (wr.x - last_right) / std::max(1, s.geo.dx) >= 3 * line_h;
			cur.r = cur.r.Union(wr);
			cur.text += (cur.text.empty() ? "" : gap ? "\xE3\x80\x80" : " ") + ol.word_text[i];
			last_right = wr.Right();
		}
		flush();
	}
	blocks = GroupLines(found);
	return true;
}

std::string LanguageClause(const WorkerConfig &wc)
{
	const LangInfo *src = FindLanguage(wc.source_code.c_str());
	return (!wc.source_code.empty() && src) ? std::string(src->english) : std::string();
}

std::string ChatBody(const std::string &system, const std::string &user_content_json, const std::string &schema, int max_tokens)
{
	std::string body = "{\"messages\":[";
	if (!system.empty())
		body += "{\"role\":\"system\",\"content\":" + JQuote(system) + "},";
	body += "{\"role\":\"user\",\"content\":" + user_content_json + "}],";
	body += "\"temperature\":0.2,\"stream\":false,\"cache_prompt\":true,";
	body += "\"max_tokens\":" + std::to_string(max_tokens) + ",";
	body += "\"chat_template_kwargs\":{\"enable_thinking\":false},";
	body += "\"response_format\":{\"type\":\"json_schema\",\"json_schema\":{\"name\":\"reply\",\"schema\":" + schema + "}}}";
	return body;
}

const wchar_t kBadForm[] = L"the model did not answer in the expected form";

// JSON cut off mid-way, closed: the open string ends, a dangling comma or key
// goes, and the open arrays and objects are closed in order.
std::string CloseJson(std::string s)
{
	std::vector<char> open;
	bool in_str = false, esc = false;
	size_t key_at = std::string::npos;   // where an object's key with no value yet starts
	for (size_t i = 0; i < s.size(); i++)
	{
		const char c = s[i];
		if (in_str)
		{
			if (esc)
				esc = false;
			else if (c == '\\')
				esc = true;
			else if (c == '"')
				in_str = false;
			continue;
		}
		if (c == '"')
		{
			in_str = true;
			if (!open.empty() && open.back() == '{' && key_at == std::string::npos)
				key_at = i;
		}
		else if (c == ':')
			key_at = std::string::npos - 1;   // the key has its value coming
		else if (c == ',')
			key_at = std::string::npos;
		else if (c == '{' || c == '[')
		{
			open.push_back(c);
			key_at = std::string::npos;
		}
		else if ((c == '}' || c == ']') && !open.empty())
		{
			open.pop_back();
			key_at = std::string::npos - 1;
		}
	}
	if (esc)
		s.pop_back();
	if (key_at < s.size())
		s.erase(key_at);   // a key with no value yet: it goes
	else if (in_str)
	{
		// Cut inside a value: no half UTF-8 character at its end.
		size_t k = s.size();
		while (k > 0 && ((unsigned char)s[k - 1] & 0xC0) == 0x80)
			k--;
		if (k > 0)
		{
			const unsigned char lead = (unsigned char)s[k - 1];
			const size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
			if (s.size() - (k - 1) < need)
				s.erase(k - 1);
		}
		s += '"';
	}
	while (!s.empty() && (s.back() == ' ' || s.back() == '\n' || s.back() == '\r' || s.back() == '\t'))
		s.pop_back();
	if (!s.empty() && s.back() == ',')
		s.pop_back();
	else if (!s.empty() && s.back() == ':')
		s += "\"\"";
	for (auto it = open.rbegin(); it != open.rend(); ++it)
		s += *it == '{' ? '}' : ']';
	return s;
}

// A piece of up to 8 characters said over and over is said 3 times.
void SqueezeRepeats(JValue &v)
{
	for (JValue &x : v.a)
		SqueezeRepeats(x);
	for (auto &kv : v.o)
		SqueezeRepeats(kv.second);
	if (v.t != JValue::Str)
		return;
	std::vector<std::string> cp;   // UTF-8 characters
	for (size_t i = 0; i < v.s.size();)
	{
		size_t n = 1;
		while (i + n < v.s.size() && ((unsigned char)v.s[i + n] & 0xC0) == 0x80)
			n++;
		cp.push_back(v.s.substr(i, n));
		i += n;
	}
	for (size_t p = 1; p <= 8; p++)
		for (size_t i = 0; i + p <= cp.size(); i++)
		{
			size_t reps = 1;
			while (i + (reps + 1) * p <= cp.size() && std::equal(cp.begin() + i, cp.begin() + i + p, cp.begin() + i + reps * p))
				reps++;
			if (reps > 3)
				cp.erase(cp.begin() + i + 3 * p, cp.begin() + i + reps * p);
		}
	v.s.clear();
	for (const std::string &c : cp)
		v.s += c;
	while (!v.s.empty() && v.s.back() == ' ')
		v.s.pop_back();
}

bool Chat(Server &srv, const std::string &body, int timeout_ms, JValue &reply, std::wstring &err)
{
	std::string resp;
	const int code = srv.Request("POST", "/v1/chat/completions", body, resp, timeout_ms);
	if (code != 200)
	{
		if (g_quit || !g_want_server)
			return false;
		err = code ? L"llama-server answered HTTP " + std::to_wstring(code) : L"llama-server did not answer";
		JValue j;
		if (code && JParse(resp, j))
			if (const JValue *e = j.Get("error"))
				if (const JValue *m = e->Get("message"))
					err += L": " + FromUtf8(m->s);
		return false;
	}
	JValue j;
	if (!JParse(resp, j))
	{
		err = L"llama-server sent something unreadable";
		return false;
	}
	const JValue *choices = j.Get("choices");
	if (!choices || choices->t != JValue::Arr || choices->a.empty())
	{
		err = L"llama-server sent no answer";
		return false;
	}
	const JValue *msg = choices->a[0].Get("message");
	const JValue *content = msg ? msg->Get("content") : NULL;
	if (content && JParse(content->s, reply))
		return true;
	// Cut off at max_tokens (a small model going round "・・・・…"): close what it
	// wrote and take the answer with the repeats squeezed out.
	const JValue *finish = choices->a[0].Get("finish_reason");
	if (content && finish && finish->Str_() == "length" && JParse(CloseJson(content->s), reply))
	{
		SqueezeRepeats(reply);
		return true;
	}
	err = kBadForm;
	return false;
}

std::deque<std::pair<std::string, std::string>> g_context;   // worker only

bool SameText(const std::string &a, const std::string &b);

// Text in kana, kanji or hangul can't already be in a language written
// otherwise: handed back as it was, it went untranslated (and is no answer
// to keep).
bool HasCjk(const std::string &s)
{
	for (size_t i = 0; i + 2 < s.size(); i++)
	{
		const unsigned char c = (unsigned char)s[i];
		if (c < 0xE0 || c > 0xEF)
			continue;
		const unsigned cp = ((c & 0x0Fu) << 12) | (((unsigned char)s[i + 1] & 0x3Fu) << 6) | ((unsigned char)s[i + 2] & 0x3Fu);
		if (cp >= 0x2E80)   // CJK radicals on: kana, hangul, ideographs, full-width forms
			return true;
		i += 2;
	}
	return false;
}

bool MustChange(const WorkerConfig &wc, const std::string &source)
{
	const std::string code = wc.target.code ? wc.target.code : "";
	return HasCjk(source) && code.compare(0, 2, "ja") != 0 && code.compare(0, 2, "zh") != 0;
}

// Japanese in kana alone (old games write so) with its kanji put in by the IME:
// translators read it far better. "" for anything else.
std::string KanjiFor(const WorkerConfig &wc, const std::string &text)
{
	if (!wc.source_code.empty() && wc.source_code != "ja")
		return std::string();
	int kana = 0, hiragana = 0, kanji = 0;
	for (wchar_t c : FromUtf8(text))
	{
		if (c >= 0x3041 && c <= 0x30FA)
		{
			kana++;
			hiragana += c <= 0x309F;
		}
		else if (c >= 0x4E00 && c <= 0x9FFF)
			kanji++;
		else if (c >= 0xAC00 && c <= 0xD7AF)
			return std::string();   // Korean
	}
	// Katakana alone (names, menus) is written right already.
	if (hiragana < 4 || kanji * 8 > kana)
		return std::string();
	const std::string k = KanaToKanji(text);
	return k == text ? std::string() : k;
}

bool TranslateTexts(Server &srv, const WorkerConfig &wc, std::vector<Block *> &items, std::wstring &err)
{
	if (items.empty())
		return true;
	const std::string target = wc.target.english;
	const std::string src = LanguageClause(wc);
	std::string sys = "You translate text from a video game into " + target + ".";
	if (!src.empty())
		sys += " The game is in " + src + ".";
	if (!wc.title.empty())
		sys += " The game is \"" + wc.title + "\".";
	sys += " The text was read off the screen and may have small recognition mistakes; fix obvious ones from context."
	       " Keep names, places and items consistent with the earlier lines."
	       " Lines inside one item are one passage: translate it as a whole."
	       " Write natural " + target + " short enough for a game's text box."
	       " If an item is already in " + target + ", return it unchanged.";

	std::string context;
	if (!g_context.empty())
	{
		context += "The story so far (earlier text and its translation):\n";
		auto one_line = [](std::string t) {
			std::replace(t.begin(), t.end(), '\n', ' ');
			return t;
		};
		for (auto &c : g_context)
			context += "- " + one_line(c.first) + (c.second.empty() ? std::string() : " => " + one_line(c.second)) + "\n";
		context += "\n";
	}
	// A menu's choices go one by one; their answers come back in order.
	struct Item
	{
		Block *b;
		size_t line;
		std::string text;
		std::string kanji;   // kana text with the IME's kanji, a reading aid
	};
	std::vector<Item> flat;
	for (Block *b : items)
	{
		if (b->list)
		{
			const std::vector<std::string> lines = SplitLines(b->source);
			for (size_t k = 0; k < lines.size(); k++)
				flat.push_back({ b, k, lines[k], KanjiFor(wc, lines[k]) });
		}
		else
			flat.push_back({ b, 0, b->source, KanjiFor(wc, b->source) });
	}
	if (std::any_of(flat.begin(), flat.end(), [](const Item &it) { return !it.kanji.empty(); }))
		sys += " An item written in kana alone may come with \"kanji\": the same text with kanji put in by an input method,"
		       " to help reading it. It can be wrong, above all about names: the \"text\" is what the game says.";
	if (std::any_of(flat.begin(), flat.end(), [](const Item &it) { return it.text.find("{1}") != std::string::npos; }))
		sys += " {1}, {2} in an item stand for a name or number the game puts there: keep them as they are.";
	// The text handed back, as written or with the IME's kanji, is no answer.
	auto handed_back = [&](size_t k, const std::string &answer) {
		return MustChange(wc, flat[k].text) && (SameText(answer, flat[k].text) || (!flat[k].kanji.empty() && SameText(answer, flat[k].kanji)));
	};

	const std::string schema =
		"{\"type\":\"object\",\"properties\":{\"items\":{\"type\":\"array\",\"items\":{\"type\":\"object\","
		"\"properties\":{\"id\":{\"type\":\"integer\"},\"text\":{\"type\":\"string\"}},\"required\":[\"id\",\"text\"]}}},"
		"\"required\":[\"items\"]}";
	std::vector<std::string> got(flat.size());
	std::vector<bool> have(flat.size(), false);
	enum { ASK_FAILED, ASK_BAD_FORM, ASK_OK };
	auto ask = [&](const std::vector<size_t> &ids, bool again, std::wstring &e) {
		std::string user = context;
		if (again)
			user += "These items are not in " + target + " yet: translate every one of them into " + target + ".\n";
		user += "Translate each item. Items marked \"choice\" are menu choices: keep them short.\n{\"items\":[";
		size_t chars = 0;
		for (size_t n = 0; n < ids.size(); n++)
		{
			const Item &it = flat[ids[n]];
			user += (n ? "," : "") + std::string("{\"id\":") + std::to_string(ids[n]) + ",\"text\":" + JQuote(it.text) +
			        (it.kanji.empty() ? std::string() : ",\"kanji\":" + JQuote(it.kanji)) + (it.b->list ? ",\"choice\":true}" : "}");
			chars += it.text.size();
		}
		user += "]}";
		const int max_tokens = (int)std::min<size_t>(2048, 96 + chars * 3);
		JValue reply;
		if (!Chat(srv, ChatBody(sys, JQuote(user), schema, max_tokens), 180000, reply, e))
			return ASK_FAILED;
		const JValue *arr = reply.Get("items");
		if (!arr || arr->t != JValue::Arr)
			return ASK_BAD_FORM;
		bool any_id = false;
		for (const JValue &it : arr->a)
		{
			const JValue *id = it.Get("id"), *text = it.Get("text");
			if (!id || !text || text->t != JValue::Str)
				continue;
			// Small models write the id as a string now and then.
			long long k = -1;
			if (id->t == JValue::Num)
				k = (long long)id->n;
			else if (id->t == JValue::Str && !id->s.empty() && id->s[0] >= '0' && id->s[0] <= '9')
				k = atoll(id->s.c_str());
			if (k < 0 || std::find(ids.begin(), ids.end(), (size_t)k) == ids.end())
				continue;
			any_id = true;
			if ((text->s.empty() && !flat[(size_t)k].text.empty()) || handed_back((size_t)k, text->s))
				continue;   // an empty answer, or the text handed back, is no answer
			got[(size_t)k] = text->s;
			have[(size_t)k] = true;
		}
		// No ids to go by, but one answer per item: they came in order.
		if (!any_id && arr->a.size() == ids.size())
			for (size_t n = 0; n < ids.size(); n++)
			{
				const JValue *text = arr->a[n].Get("text");
				if (text && text->t == JValue::Str && (!text->s.empty() || flat[ids[n]].text.empty()) && !handed_back(ids[n], text->s))
				{
					got[ids[n]] = text->s;
					have[ids[n]] = true;
				}
			}
		return ASK_OK;
	};
	// A small model can leave items out (or answer out of form): those are
	// asked for once more on their own. What still has none shows in the
	// report as read but not translated.
	std::vector<size_t> ids;
	for (size_t k = 0; k < flat.size(); k++)
		ids.push_back(k);
	int res = ask(ids, false, err);
	if (res == ASK_FAILED)
		return false;
	ids.clear();
	for (size_t k = 0; k < flat.size(); k++)
		if (!have[k])
			ids.push_back(k);
	if (!ids.empty())
	{
		res = ask(ids, true, err);
		if (res == ASK_FAILED)
			return false;
	}
	if (res == ASK_BAD_FORM && std::none_of(have.begin(), have.end(), [](bool h) { return h; }))
	{
		err = kBadForm;
		return false;
	}
	err.clear();
	for (Block *b : items)
	{
		std::vector<std::string> parts;
		bool all = true;
		for (size_t k = 0; k < flat.size(); k++)
			if (flat[k].b == b)
			{
				all &= have[k];
				parts.push_back(got[k]);
			}
		if (all)
		{
			// A passage is laid out again to fit the box: no line breaks of its own.
			b->translation = JoinLines(parts);
			if (!b->list)
				std::replace(b->translation.begin(), b->translation.end(), '\n', ' ');
			b->done = true;
		}
	}
	return true;
}

std::string ImagePart(const std::vector<uint8> &rgb, int w, int h)
{
	return "{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:image/png;base64," + PngBase64(rgb, w, h) + "\"}}";
}

// The language a text is in, as Opus-MT names it: the game's when set, else
// by its script (kana or kanji alone: Japanese, as most games; hangul: Korean).
std::string PackSource(const WorkerConfig &wc, const std::string &text)
{
	if (!wc.source_code.empty())
		return PackLang(wc.source_code.c_str());
	bool han = false;
	for (wchar_t c : FromUtf8(text))
	{
		if (c >= 0xAC00 && c <= 0xD7AF)
			return "ko";
		if (c >= 0x3040 && c <= 0x30FF)
			return "ja";
		han |= c >= 0x4E00 && c <= 0x9FFF;
	}
	return han ? "ja" : "en";
}

// Translation packs instead of a model: each item (a menu's choices one by one)
// through the packs from its language to the target's.
bool TranslateWithPacks(const WorkerConfig &wc, std::vector<Block *> &items, std::wstring &err)
{
	const std::string to = PackLang(wc.target.code);
	const int threads = wc.cfg.Threads > 0 ? wc.cfg.Threads : std::min(4, std::max(1, DetectHardware().cores));
	for (Block *b : items)
	{
		std::vector<std::string> parts = b->list ? SplitLines(b->source) : std::vector<std::string>(1, b->source);
		for (std::string &part : parts)
		{
			const std::string from = PackSource(wc, part);
			if (from == to)
				continue;   // already in the target language
			const std::vector<const PackInfo *> route = PackRoute(from, to);
			if (route.empty())
			{
				err = L"no translation pack goes from " + FromUtf8(from) + L" to " + FromUtf8(to);
				return false;
			}
			std::vector<std::string> out;
			// A pack reads one text: kana alone goes with the IME's kanji.
			const std::string kanji = KanjiFor(wc, part);
			if (!PackTranslate(route, threads, std::vector<std::string>(1, kanji.empty() ? part : kanji), out, err))
				return false;
			part = out.empty() ? std::string() : out[0];
		}
		b->translation = JoinLines(parts);
		b->done = true;
	}
	return true;
}

bool ReadBlockWithVision(const S9xTr::Snapshot &s, const WorkerConfig &wc, Block &b, bool read_only, std::wstring &err)
{
	const int dx = s.geo.dx, dy = s.geo.dy;
	S9xTr::Rect r = { b.rect.x - 2 * dx, b.rect.y - 2 * dy, b.rect.w + 4 * dx, b.rect.h + 4 * dy };
	r = r.Intersect(s.geo.crop);
	std::vector<uint8> rgb;
	int w, h;
	Enlarge(s, r, std::max(2, std::min(4, wc.cfg.VisionDetail)), false, rgb, w, h);

	const std::string target = wc.target.english;
	const std::string src = LanguageClause(wc);
	if (b.list && b.box >= 0)
	{
		// A menu: its choices one by one, top to bottom.
		// No game title here: a small model "reads" it off a crop it can't make out.
		std::string prompt = "This picture is a menu cut from a video game screen";
		prompt += ". Its choices are one per line, top to bottom. Read each line's " + (src.empty() ? std::string("") : src + " ") +
		          (read_only ? std::string("text exactly as written. Leave out any cursor or arrow.")
		                     : "text exactly as written and translate it into " + target + ", short like a menu choice. Leave out any cursor or arrow.");
		const std::string content = "[" + ImagePart(rgb, w, h) + ",{\"type\":\"text\",\"text\":" + JQuote(prompt) + "}]";
		const std::string schema =
			"{\"type\":\"object\",\"properties\":{\"lines\":{\"type\":\"array\",\"items\":{\"type\":\"object\",\"properties\":{"
			"\"text\":{\"type\":\"string\"},\"translation\":{\"type\":\"string\"}},\"required\":[\"text\",\"translation\"]}}},"
			"\"required\":[\"lines\"]}";
		JValue reply;
		if (!Chat(g_server, ChatBody(std::string(), content, schema, 512), 300000, reply, err))
			return false;
		std::vector<std::string> texts, trs;
		if (const JValue *arr = reply.Get("lines"))
			for (const JValue &it : arr->a)
			{
				const JValue *t = it.Get("text"), *tr = it.Get("translation");
				if (t && t->t == JValue::Str && !t->s.empty() && (read_only || (tr && tr->t == JValue::Str && !tr->s.empty())))
				{
					texts.push_back(t->s);
					trs.push_back(tr && tr->t == JValue::Str ? tr->s : std::string());
				}
			}
		b.source = JoinLines(texts);
		b.translation = read_only ? std::string() : JoinLines(trs);
		b.done = !read_only;
		return true;
	}
	std::string prompt = "This picture is cut from a video game screen";
	if (b.vertical)
		prompt += ". The text is written vertically, top to bottom";
	if (read_only)
		prompt += ". Write out the " + (src.empty() ? std::string("") : src + " ") +
		          "text in it exactly as written, every line. If it holds no readable text, give an empty string.";
	else
		prompt += ". Read the " + (src.empty() ? std::string("") : src + " ") + "text in it exactly as written, then translate it into " +
		          target + ". If it holds no readable text, give empty strings.";
	const std::string content = "[" + ImagePart(rgb, w, h) + ",{\"type\":\"text\",\"text\":" + JQuote(prompt) + "}]";
	const std::string schema = read_only
		? "{\"type\":\"object\",\"properties\":{\"text\":{\"type\":\"string\"}},\"required\":[\"text\"]}"
		: "{\"type\":\"object\",\"properties\":{\"text\":{\"type\":\"string\"},\"translation\":{\"type\":\"string\"}},"
		  "\"required\":[\"text\",\"translation\"]}";
	// As many tokens as the crop can hold text for: a model going round in a loop
	// is cut off soon (glyphs a line height square, twice over).
	const int gw = b.rect.w / dx, gh = b.rect.h / dy;
	const int lh = std::max(4, b.line_h > 0 ? b.line_h / (b.vertical ? dx : dy) : std::min(gw, gh));
	const int glyphs = 2 * std::max(1, gw / lh) * std::max(1, gh / lh) + 4;
	const int max_tokens = std::min(512, (read_only ? 48 : 96) + glyphs * (read_only ? 3 : 6));
	JValue reply;
	if (!Chat(g_server, ChatBody(std::string(), content, schema, max_tokens), 300000, reply, err))
		return false;
	const JValue *text = reply.Get("text"), *tr = reply.Get("translation");
	if (text && text->t == JValue::Str)
		b.source = text->s;
	if (!read_only && tr && tr->t == JValue::Str)
		b.translation = tr->s;
	b.done = !read_only;
	return true;
}

// Rows with ink inside a rect: their typical height is the line height.
int LineHeightIn(const S9xTr::Snapshot &s, const S9xTr::Rect &r)
{
	std::vector<int> runs;
	int run = 0;
	for (int y = r.y; y < r.Bottom(); y++)
	{
		const uint16 bg = s.At(r.x, y);
		bool ink = false;
		for (int x = r.x; x < r.Right() && !ink; x++)
			ink = s.At(x, y) != bg;
		if (ink)
			run++;
		else if (run)
		{
			runs.push_back(run);
			run = 0;
		}
	}
	if (run)
		runs.push_back(run);
	const int m = Median(runs);
	return m ? m : r.h;
}

// Worker only: pictures the model read as empty. One empty answer can be the
// model stumbling; only twice in a row is taken as no text.
std::unordered_map<uint64, int> g_nothing_here;

bool NothingHere(uint64 h)
{
	auto it = g_nothing_here.find(h);
	return it != g_nothing_here.end() && it->second >= 2;
}

// A line of text the vision model found: the place it was on, and with
// coordinates asked for, where on it (frame coords; else the whole place).
// Lines of one passage (a dialogue, a sentence) share a group; each menu
// choice has its own.
struct Found
{
	size_t place = 0;
	S9xTr::Rect rect;    // pulled onto the pixels that differ from around it
	S9xTr::Rect rough;   // as the model gave it
	std::string text;
	int group = 0;
	bool vertical = false;
};

// Detection: the vision model is shown only where text may be, every place
// packed into one picture (fewer picture tokens, one call), and says what each
// line says and, when asked, where it is. Each place is numbered in the margin:
// a model's coordinates drift down a tall picture, the number it reads doesn't.
bool DetectWithVision(const S9xTr::Snapshot &s, const WorkerConfig &wc, const std::vector<S9xTr::Rect> &places, bool want_boxes,
                      std::vector<Found> &out, std::wstring &err)
{
	const int scale = std::max(2, std::min(4, wc.cfg.VisionDetail)), gap = 16, label = 48;
	const int dx = s.geo.dx, dy = s.geo.dy;
	struct Piece
	{
		size_t place;
		S9xTr::Rect r;
		int y, w, h;
		uint64 key;
		std::vector<uint8> rgb;
	};
	std::vector<Piece> pieces;
	int W = 0, H = 0;
	for (size_t i = 0; i < places.size(); i++)
	{
		Piece pc;
		pc.place = i;
		pc.r = places[i].Intersect(s.geo.crop);
		if (pc.r.Empty())
			continue;
		pc.key = S9xTr::HashPixels(s.Ptr(pc.r.x, pc.r.y), s.geo.crop.w, pc.r.w, pc.r.h);
		if (!s.forced && NothingHere(pc.key))
			continue;   // read as empty twice before
		Enlarge(s, pc.r, scale, false, pc.rgb, pc.w, pc.h);
		if (pc.w <= 0 || pc.h <= 0)
			continue;
		H += pieces.empty() ? 0 : gap;
		pc.y = H;
		H += pc.h;
		W = std::max(W, pc.w);
		pieces.push_back(std::move(pc));
	}
	if (pieces.empty())
		return true;
	// One above the other on grey, each number black on white beside it.
	W += label;
	std::vector<uint8> sheet((size_t)W * H * 3, 0x80);
	for (size_t i = 0; i < pieces.size(); i++)
	{
		const Piece &pc = pieces[i];
		for (int y = 0; y < pc.h; y++)
			memcpy(&sheet[((size_t)(pc.y + y) * W + label) * 3], &pc.rgb[(size_t)y * pc.w * 3], (size_t)pc.w * 3);
		const int cy = pc.y + pc.h / 2, top = std::max(0, cy - 18), bottom = std::min(H, cy + 18);
		for (int y = top; y < bottom; y++)
			memset(&sheet[((size_t)y * W + 4) * 3], 0xFF, (size_t)(label - 10) * 3);
		S9xTr::TextMask m;
		if (Rasterize(std::to_string(i + 1), 28, label - 10, 1, 1, false, 0, L"Arial", m))
			for (int y = 0; y < m.h; y++)
				for (int x = 0; x < m.w; x++)
				{
					const int sx = 4 + (label - 10 - m.w) / 2 + x, sy = cy - m.h / 2 + y;
					if (m.ink[(size_t)y * m.w + x] && sx >= 0 && sx < W && sy >= 0 && sy < H)
						memset(&sheet[((size_t)sy * W + sx) * 3], 0, 3);
				}
	}

	const std::string src = LanguageClause(wc);
	std::string prompt = "This picture holds " + std::to_string(pieces.size()) +
	                     (pieces.size() > 1 ? " pieces of a video game screen, one above the other on grey, each"
	                                        : " piece of a video game screen,") + " with its number on the left";
	prompt += ". Find every line of " + (src.empty() ? std::string("") : src + " ") +
	          "text in it: dialogue, menus, buttons, names, signs, titles. Each line, menu choice or button is its own entry; "
	          "text written vertically is one entry per column. For each give piece = the number of the piece it is on, ";
	if (want_boxes)
		prompt += "box = [x0, y0, x1, y1] as coordinates from 0 to 1000 relative to the picture's width and height, ";
	prompt += "text = the line exactly as written, and block = a number the lines of one sentence or dialogue share (each menu "
	          "choice, button, name or label gets its own). Leave out the piece numbers, text already in " + std::string(wc.target.english) +
	          " and anything that is not text.";
	const std::string content = "[" + ImagePart(sheet, W, H) + ",{\"type\":\"text\",\"text\":" + JQuote(prompt) + "}]";
	const std::string schema = want_boxes
		? "{\"type\":\"object\",\"properties\":{\"lines\":{\"type\":\"array\",\"items\":{\"type\":\"object\",\"properties\":{"
		  "\"piece\":{\"type\":\"integer\"},\"box\":{\"type\":\"array\",\"items\":{\"type\":\"integer\"}},\"text\":{\"type\":\"string\"},"
		  "\"block\":{\"type\":\"integer\"}},\"required\":[\"piece\",\"box\",\"text\"]}}},\"required\":[\"lines\"]}"
		: "{\"type\":\"object\",\"properties\":{\"lines\":{\"type\":\"array\",\"items\":{\"type\":\"object\",\"properties\":{"
		  "\"piece\":{\"type\":\"integer\"},\"text\":{\"type\":\"string\"},\"block\":{\"type\":\"integer\"}},"
		  "\"required\":[\"piece\",\"text\"]}}},\"required\":[\"lines\"]}";
	JValue reply;
	if (!Chat(g_server, ChatBody(std::string(), content, schema, 1536), 300000, reply, err))
		return false;
	const JValue *arr = reply.Get("lines");
	if (!arr || arr->t != JValue::Arr)
	{
		err = kBadForm;
		return false;
	}
	std::vector<bool> got(pieces.size(), false);
	for (size_t n = 0; n < arr->a.size(); n++)
	{
		const JValue &it = arr->a[n];
		const JValue *box = it.Get("box"), *text = it.Get("text"), *block = it.Get("block"), *piece = it.Get("piece");
		if (!text || text->t != JValue::Str || text->s.empty())
			continue;
		const bool has_box = box && box->t == JValue::Arr && box->a.size() == 4;
		if (want_boxes && !has_box)
			continue;
		double v[4] = { 0, 0, 0, 0 };
		for (int i = 0; has_box && i < 4; i++)
			v[i] = box->a[i].t == JValue::Num ? box->a[i].n : 0;
		// Some models answer in pixels whatever they're told.
		const bool px = v[0] > 1000 || v[1] > 1000 || v[2] > 1000 || v[3] > 1000;
		const double sx = px ? 1.0 : W / 1000.0, sy = px ? 1.0 : H / 1000.0;
		const double X0 = std::min(v[0], v[2]) * sx, X1 = std::max(v[0], v[2]) * sx;
		const double Y0 = std::min(v[1], v[3]) * sy, Y1 = std::max(v[1], v[3]) * sy;
		// The piece it lies on: its number, else the one its middle is in or nearest.
		const int pn = piece && piece->t == JValue::Num ? (int)piece->n : 0;
		size_t k = 0;
		if (pn >= 1 && pn <= (int)pieces.size())
			k = (size_t)pn - 1;
		else if (has_box)
		{
			const double cy = (Y0 + Y1) / 2;
			double best = 1e18;
			for (size_t i = 0; i < pieces.size(); i++)
			{
				const double d = cy < pieces[i].y ? pieces[i].y - cy : cy >= pieces[i].y + pieces[i].h ? cy - (pieces[i].y + pieces[i].h) : 0;
				if (d < best)
				{
					best = d;
					k = i;
				}
			}
		}
		else
			continue;
		// The number it was told to leave out.
		bool digits = true;
		for (char c : text->s)
			digits &= (c >= '0' && c <= '9') || c == ' ';
		if ((digits && atoi(text->s.c_str()) == (int)k + 1) || (has_box && X1 <= label))
			continue;
		const Piece &pc = pieces[k];
		Found f;
		f.place = pc.place;
		f.rect = f.rough = pc.r;
		if (has_box)
		{
			auto fx = [&](double X) { return pc.r.x + (int)(std::max(0.0, std::min((double)pc.w, X - label)) * dx / scale); };
			auto fy = [&](double Y) { return pc.r.y + (int)(std::max(0.0, std::min((double)pc.h, Y - pc.y)) * dy / scale); };
			f.rough = S9xTr::Rect{ fx(X0), fy(Y0), fx(X1) - fx(X0) + dx, fy(Y1) - fy(Y0) + dy }.Intersect(pc.r);
			if (f.rough.Empty())
				continue;
			f.rect = S9xTr::SnapToText(s, f.rough).Intersect(pc.r);
			if (f.rect.Empty())
				f.rect = f.rough;
		}
		f.text = text->s;
		std::replace(f.text.begin(), f.text.end(), '\n', ' ');
		f.group = block && block->t == JValue::Num ? (int)block->n : 100000 + (int)n;
		size_t chars = 0;
		for (size_t i = 0; i < f.text.size(); i += std::max<size_t>(1, Utf8Len(f.text, i)))
			chars++;
		f.vertical = chars >= 2 && f.rect.h * dx > f.rect.w * dy * 3 / 2;
		out.push_back(f);
		got[k] = true;
	}
	for (size_t i = 0; i < pieces.size(); i++)
		if (got[i])
			g_nothing_here.erase(pieces[i].key);
		else
			g_nothing_here[pieces[i].key]++;
	return true;
}

bool SameText(const std::string &a, const std::string &b)
{
	auto norm = [](const std::string &s) {
		std::wstring w = FromUtf8(s), out;
		for (wchar_t c : w)
			if (!iswspace(c) && !iswpunct(c))
				out += (wchar_t)towlower(c);
		return out;
	};
	return norm(a) == norm(b);
}

Cache g_cache;   // worker only

// ---- The game's font, learned: translate/cache/<crc>.glyphs ----
// Each glyph a model has read is kept by its exact pixels; a line made only
// of glyphs seen before then reads itself, no model needed. A glyph read as
// two different characters is never trusted again.
class GlyphBook
{
public:
	void Load(const std::string &game)
	{
		if (game == game_)
			return;
		game_ = game;
		Clear();
		path_.clear();
		if (game.empty())
			return;
		const std::wstring dir = TranslateDir() + L"\\cache";
		CreateDirectoryW(TranslateDir().c_str(), NULL);
		CreateDirectoryW(dir.c_str(), NULL);
		path_ = dir + L"\\" + FromUtf8(game) + L".glyphs";
		FILE *f = _wfopen(path_.c_str(), L"rb");
		if (!f)
			return;
		std::string line;
		char buf[1024];
		while (fgets(buf, sizeof(buf), f))
		{
			line += buf;
			if (line.empty() || line.back() != '\n')
				continue;
			line.pop_back();
			const std::vector<std::string> fl = SplitTabs(line);
			const uint64 key = fl.size() >= 2 ? _strtoui64(fl[1].c_str(), NULL, 16) : 0;
			if (fl.size() == 4 && fl[0] == "G" && !bad_.count(key))
			{
				glyphs_[key] = Unescape(fl[3]);
				lengths_.insert(atoi(fl[2].c_str()));
			}
			else if (fl.size() == 2 && fl[0] == "X")
			{
				bad_.insert(key);
				glyphs_.erase(key);
			}
			else if (fl.size() == 3 && fl[0] == "S")
			{
				plain_gap_ = atoi(fl[1].c_str());
				space_gap_ = atoi(fl[2].c_str());
			}
			line.clear();
		}
		fclose(f);
	}

	// The line's text from glyphs seen before, or false.
	bool Read(const S9xTr::Snapshot &s, const S9xTr::TextBox &b, const S9xTr::Rect &line, std::string &out) const
	{
		if (glyphs_.empty())
			return false;
		const std::vector<int> lengths(lengths_.rbegin(), lengths_.rend());
		const std::vector<S9xTr::GlyphCell> cells =
			S9xTr::TileLine(s, b, line, [&](uint64 k) { return glyphs_.count(k) != 0; }, lengths);
		if (cells.empty())
			return false;
		const int d = b.vertical ? s.geo.dy : s.geo.dx;
		const int space_at = space_gap_ == INT32_MAX ? INT32_MAX
		                     : plain_gap_ < 0          ? space_gap_
		                                               : std::max(plain_gap_ + 1, (plain_gap_ + space_gap_ + 1) / 2);
		out.clear();
		for (size_t k = 0; k < cells.size(); k++)
		{
			const int gap = cells[k].gap;
			if (k && gap >= space_at)
				out += ' ';
			else if (k && space_at == INT32_MAX && gap >= 4 * d && (plain_gap_ < 0 || gap > 2 * plain_gap_))
				return false;   // a word break, maybe, never seen with its space
			out += glyphs_.at(cells[k].key);
		}
		return true;
	}

	// What a model read the line as: each glyph's character, kept.
	void Learn(const S9xTr::Snapshot &s, const S9xTr::TextBox &b, const S9xTr::Rect &line, const std::string &text)
	{
		if (path_.empty())
			return;
		std::vector<std::string> chars;
		std::vector<bool> spaced;
		bool space = false, even = true;   // all in a monospaced script (kana, kanji, full-width)
		for (size_t i = 0; i < text.size();)
		{
			const unsigned char c = (unsigned char)text[i];
			const size_t n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
			const std::string ch = text.substr(i, n);
			i += n;
			if (ch == " " || ch == "\xE3\x80\x80")   // and the ideographic space
			{
				space = !chars.empty();
				continue;
			}
			even &= n == 3 && (((c & 0x0Fu) << 12) | (((unsigned char)ch[1] & 0x3Fu) << 6)) >= 0x2E80;
			chars.push_back(Narrow(ch));
			spaced.push_back(space);
			space = false;
		}
		if (chars.empty() || chars.size() > 160)
			return;
		const std::vector<S9xTr::GlyphCell> cells = S9xTr::SplitLine(s, b, line, (int)chars.size(), even);
		if (cells.size() != chars.size())
			return;   // the pixels don't split into that many characters
		char hex[24];
		for (size_t k = 0; k < cells.size(); k++)
		{
			const uint64 key = cells[k].key;
			snprintf(hex, sizeof(hex), "%016llx", (unsigned long long)key);
			if (bad_.count(key))
				continue;
			auto it = glyphs_.find(key);
			if (it == glyphs_.end())
			{
				const int len = b.vertical ? cells[k].r.h : cells[k].r.w;
				glyphs_[key] = chars[k];
				lengths_.insert(len);
				Append(std::string("G\t") + hex + "\t" + std::to_string(len) + "\t" + Escape(chars[k]) + "\n");
			}
			else if (it->second != chars[k])
			{
				glyphs_.erase(it);
				bad_.insert(key);
				Append(std::string("X\t") + hex + "\n");
			}
		}
		// The widest gap with no space after it, the narrowest that had one.
		bool gaps = false;
		for (size_t k = 1; k < cells.size(); k++)
		{
			if (spaced[k] && cells[k].gap < space_gap_)
			{
				space_gap_ = cells[k].gap;
				gaps = true;
			}
			if (!spaced[k] && cells[k].gap > plain_gap_)
			{
				plain_gap_ = cells[k].gap;
				gaps = true;
			}
		}
		if (gaps)
			Append("S\t" + std::to_string(plain_gap_) + "\t" + std::to_string(space_gap_) + "\n");
	}

	void Wipe()
	{
		Clear();
		if (!path_.empty())
			DeleteFileW(path_.c_str());
	}

private:
	void Clear()
	{
		glyphs_.clear();
		bad_.clear();
		lengths_.clear();
		plain_gap_ = -1;
		space_gap_ = INT32_MAX;
	}

	// Full-width ASCII (？ vs ?) as the plain one: a model writes either.
	static std::string Narrow(const std::string &ch)
	{
		if (ch.size() == 3 && (unsigned char)ch[0] == 0xEF)
		{
			const unsigned cp = ((0xEFu & 0x0F) << 12) | (((unsigned char)ch[1] & 0x3Fu) << 6) | ((unsigned char)ch[2] & 0x3Fu);
			if (cp >= 0xFF01 && cp <= 0xFF5E)
				return std::string(1, (char)(cp - 0xFEE0));
		}
		return ch;
	}

	void Append(const std::string &line)
	{
		if (path_.empty())
			return;
		FILE *f = _wfopen(path_.c_str(), L"ab");
		if (!f)
			return;
		fwrite(line.data(), 1, line.size(), f);
		fclose(f);
	}

	std::string game_;
	std::wstring path_;
	std::unordered_map<uint64, std::string> glyphs_;
	std::unordered_set<uint64> bad_;
	std::set<int> lengths_;
	int plain_gap_ = -1, space_gap_ = INT32_MAX;
};

GlyphBook g_glyphs;   // worker only

// Joins pieces of one line: no space between characters of a script written
// without spaces (kana, kanji).
std::string JoinWords(const std::string &a, const std::string &b)
{
	if (a.empty() || b.empty())
		return a + b;
	auto cp_at = [](const std::string &s, size_t i) -> unsigned {
		const unsigned char c = (unsigned char)s[i];
		if (c >= 0xE0 && c < 0xF0 && i + 2 < s.size())
			return ((c & 0x0Fu) << 12) | (((unsigned char)s[i + 1] & 0x3Fu) << 6) | ((unsigned char)s[i + 2] & 0x3Fu);
		return c >= 0xF0 ? 0x20000u : c;   // four bytes: the CJK extension planes
	};
	size_t last = a.size() - 1;
	while (last && ((unsigned char)a[last] & 0xC0) == 0x80)
		last--;
	return cp_at(a, last) >= 0x2E80 || cp_at(b, 0) >= 0x2E80 ? a + b : a + " " + b;
}

// The vision screen's detection and placement (translation follows in Process).
// Detection: the vision model reads only where text may be: the lines of the
// boxes the pixels show that no cache or learned font knows, and changed areas
// no box explains. Placement: each line it read goes to its box line; lines in
// no box get a box of their own, built around their glyphs.
bool ReadScreen(const S9xTr::Snapshot &s, const WorkerConfig &wc, std::vector<S9xTr::TextBox> &boxes, std::vector<Block> &blocks,
                const std::vector<S9xTr::Rect> &search, const std::vector<S9xTr::Rect> &covered, ReportData &report,
                std::wstring &err)
{
	const int dx = s.geo.dx, dy = s.geo.dy;
	auto grow = [&](const S9xTr::Rect &r, int m) {
		return S9xTr::Rect{ r.x - m * dx, r.y - m * dy, r.w + 2 * m * dx, r.h + 2 * m * dy }.Intersect(s.geo.crop);
	};
	auto area = [](const S9xTr::Rect &r) { return (int64)r.w * r.h; };

	struct Pending
	{
		size_t block, place;
		std::vector<std::string> texts;
		std::vector<uint8> state;   // 0 unread, 1 read, 2 read as part of another line
	};
	std::vector<Pending> pend;
	std::vector<S9xTr::Rect> places;
	bool want_boxes = !search.empty();
	for (size_t bi = 0; bi < blocks.size(); bi++)
	{
		const Block &b = blocks[bi];
		if (b.done || b.from_glyphs || b.box < 0 || boxes[b.box].lines.empty())
			continue;
		const S9xTr::TextBox &tb = boxes[b.box];
		Pending p = { bi, 0, std::vector<std::string>(tb.lines.size()), std::vector<uint8>(tb.lines.size(), 0) };
		S9xTr::Rect unread;
		int n_unread = 0;
		for (size_t i = 0; i < tb.lines.size(); i++)
			if (g_glyphs.Read(s, tb, tb.lines[i], p.texts[i]))
			{
				p.state[i] = 1;
				report.font_lines++;
			}
			else
			{
				unread = unread.Union(tb.lines[i]);
				n_unread++;
			}
		if (!n_unread)
			continue;
		// Lines of one place told apart by where they are: coordinates needed.
		want_boxes |= n_unread > 1;
		p.place = places.size();
		places.push_back(grow(unread, 3));
		pend.push_back(std::move(p));
	}
	const size_t first_search = places.size();
	places.insert(places.end(), search.begin(), search.end());

	std::vector<Found> found;
	if (!places.empty() && !DetectWithVision(s, wc, places, want_boxes, found, err))
		return false;

	// Placement, boxes first.
	for (Pending &p : pend)
	{
		const S9xTr::TextBox &tb = boxes[blocks[p.block].box];
		std::vector<size_t> mine, unread;
		for (size_t f = 0; f < found.size(); f++)
			if (found[f].place == p.place)
				mine.push_back(f);
		for (size_t i = 0; i < tb.lines.size(); i++)
			if (!p.state[i])
				unread.push_back(i);
		if (mine.empty())
			continue;   // the model saw no text there
		// Along a line, and line after line in reading order (columns right to left).
		auto along = [&](size_t a, size_t b) {
			return tb.vertical ? found[a].rect.y < found[b].rect.y : found[a].rect.x < found[b].rect.x;
		};
		auto across = [&](size_t a, size_t b) {
			return tb.vertical ? found[a].rect.x + found[a].rect.w > found[b].rect.x + found[b].rect.w : found[a].rect.y < found[b].rect.y;
		};
		if (unread.size() == 1)
		{
			// One line: whatever it was read as, in pieces or whole.
			if (want_boxes)
				std::stable_sort(mine.begin(), mine.end(), along);
			std::string t;
			for (size_t f : mine)
				t = JoinWords(t, found[f].text);
			p.texts[unread[0]] = t;
			p.state[unread[0]] = 1;
			if (mine.size() == 1)
				g_glyphs.Learn(s, tb, tb.lines[unread[0]], t);
		}
		else if (mine.size() == unread.size())
		{
			// As many as the box has lines: one each, in order across.
			std::stable_sort(mine.begin(), mine.end(), across);
			for (size_t k = 0; k < unread.size(); k++)
			{
				p.texts[unread[k]] = found[mine[k]].text;
				p.state[unread[k]] = 1;
				g_glyphs.Learn(s, tb, tb.lines[unread[k]], found[mine[k]].text);
			}
		}
		else
		{
			// Split or joined differently: each goes to the line it covers most,
			// or, a little off, the nearest one across.
			std::vector<std::vector<size_t>> on(tb.lines.size());
			std::vector<int> spans(found.size(), 0);
			for (size_t f : mine)
			{
				int best = -1;
				int64 best_ov = 0;
				for (size_t i : unread)
				{
					const int64 ov = area(found[f].rect.Intersect(tb.lines[i]));
					if (ov > best_ov)
					{
						best_ov = ov;
						best = (int)i;
					}
				}
				for (size_t i : unread)
				{
					if (best_ov)
						break;
					const S9xTr::Rect &l = tb.lines[i], &r = found[f].rect;
					const int d = abs(tb.vertical ? (l.x + l.w / 2) - (r.x + r.w / 2) : (l.y + l.h / 2) - (r.y + r.h / 2));
					const int bd = best < 0 ? INT32_MAX
					               : abs(tb.vertical ? (tb.lines[best].x + tb.lines[best].w / 2) - (r.x + r.w / 2)
					                                 : (tb.lines[best].y + tb.lines[best].h / 2) - (r.y + r.h / 2));
					if (d < bd)
						best = (int)i;
				}
				if (best < 0)
					continue;
				on[best].push_back(f);
				spans[f] = 1;
				// Read over several box lines at once: they are all its.
				for (size_t i : unread)
					if ((int)i != best && area(found[f].rect.Intersect(tb.lines[i])) * 2 >= area(tb.lines[i]))
					{
						p.state[i] = 2;
						spans[f]++;
					}
			}
			for (size_t i : unread)
			{
				if (on[i].empty())
					continue;
				std::stable_sort(on[i].begin(), on[i].end(), along);
				std::string t;
				for (size_t f : on[i])
					t = JoinWords(t, found[f].text);
				p.texts[i] = t;
				p.state[i] = 1;
				if (on[i].size() == 1 && spans[on[i][0]] == 1)
					g_glyphs.Learn(s, tb, tb.lines[i], t);
			}
		}
		// The model read this box but skipped a line: that line alone.
		for (size_t i : unread)
		{
			if (p.state[i])
				continue;
			Block one;
			one.rect = tb.lines[i];
			one.vertical = tb.vertical;
			if (!ReadBlockWithVision(s, wc, one, true, err))
				return false;
			p.texts[i] = one.source;
			std::replace(p.texts[i].begin(), p.texts[i].end(), '\n', ' ');
			p.state[i] = 1;
			g_glyphs.Learn(s, tb, tb.lines[i], p.texts[i]);
		}
		Block &b = blocks[p.block];
		std::vector<std::string> kept;
		bool every = true;
		for (size_t i = 0; i < tb.lines.size(); i++)
		{
			every &= p.state[i] == 1 && !p.texts[i].empty();
			if (!p.texts[i].empty())
				kept.push_back(p.texts[i]);
		}
		if (b.list && !every)
			b.list = false;   // choices read together or not at all: one passage
		b.source = JoinLines(kept);
		b.translation.clear();
		b.done = false;
	}

	// Lines in no box: grouped as the model grouped them while they follow
	// one another, each group a box of its own around its glyphs.
	auto known = [&](const S9xTr::Rect &r) {
		for (const S9xTr::Rect &c : covered)
			if (c.Intersects(r))
				return true;
		for (const Block &b : blocks)
			if (b.rect.Intersects(r) || (b.box >= 0 && boxes[b.box].text.Intersects(r)))
				return true;
		return false;
	};
	std::vector<size_t> free;
	for (size_t f = 0; f < found.size(); f++)
		if (found[f].place >= first_search && !known(found[f].rect))
			free.push_back(f);
	std::stable_sort(free.begin(), free.end(), [&](size_t a, size_t b) {
		const Found &p = found[a], &q = found[b];
		if (p.group != q.group)
			return p.group < q.group;
		return p.vertical ? p.rect.x > q.rect.x : p.rect.y < q.rect.y;
	});
	std::vector<Block> added;
	for (size_t i = 0; i < free.size();)
	{
		size_t j = i + 1;
		for (; j < free.size(); j++)
		{
			const Found &p = found[free[j - 1]], &q = found[free[j]];
			if (q.group != p.group || q.vertical != p.vertical)
				break;
			// The next line: close across, overlapping along.
			const S9xTr::Rect &a = p.rect, &c = q.rect;
			const int thick = p.vertical ? std::max(a.w, c.w) : std::max(a.h, c.h);
			const int gap = p.vertical ? a.x - c.Right() : c.y - a.Bottom();
			const bool overlap = p.vertical ? std::min(a.Bottom(), c.Bottom()) > std::max(a.y, c.y)
			                                : std::min(a.Right(), c.Right()) > std::max(a.x, c.x);
			if (gap > thick * 3 / 2 || !overlap)
				break;
		}
		std::vector<S9xTr::Rect> rects;
		std::vector<std::string> texts;
		for (size_t k = i; k < j; k++)
		{
			rects.push_back(found[free[k]].rough);
			texts.push_back(found[free[k]].text);
		}
		S9xTr::TextBox tb;
		if (S9xTr::TextBoxFor(s, rects, found[free[i]].vertical, tb))
		{
			Block nb;
			nb.rect = tb.text;
			nb.line_h = tb.line_h;
			nb.vertical = tb.vertical;
			nb.box = (int)boxes.size();
			nb.source = JoinLines(texts);
			boxes.push_back(tb);
			added.push_back(nb);
		}
		i = j;
	}
	blocks.insert(blocks.end(), added.begin(), added.end());
	return true;
}

// ---- Scan Game: the game's whole text, decoded from the ROM; translated live ----

struct ScanState
{
	enum { NONE, FONT, READY };
	std::string game;                                  // the game key it belongs to
	S9xTr::ScanRules rules;
	std::vector<uint8> rom;
	std::vector<S9xTr::ScanPage> pages;
	std::vector<uint8> cells;                          // code -> 8 px cells it takes across (picture fonts)
	std::vector<std::string> texts;                    // per page; {1}, {2} where names and numbers go
	std::unordered_map<uint32, std::string> chars;     // glyph key -> what it is ("" = not a letter)
	std::unordered_map<uint32, std::string> sheet;     // glyph key -> as read alone, while the font is read
	std::unordered_map<uint32, std::map<wchar_t, int>> votes;   // glyph key -> as read in lines of the script
	int step = NONE;
	size_t ahead = 0;   // pages gone through by translating ahead
};
ScanState g_scan;   // the worker's own
// Handed over from the emulation thread, under g_lock.
bool g_scan_found = false;
S9xTr::ScanRules g_scan_rules;
std::vector<uint8> g_scan_rom;
std::string g_scan_game;
std::wstring g_scan_status;   // for the settings dialog, under g_lock
std::atomic<bool> g_scan_more{ false };   // the worker has scan work left
std::atomic<bool> g_scan_busy{ false };   // Scan Game clicked and not finished (the dialog's button waits)
std::atomic<int> g_scan_progress{ -1 };   // 0..1000 while it works, -1 when there's nothing to show
std::atomic<bool> g_scan_cancel{ false }; // Stop pressed

// translate\tmap\<CRC>.tmap: how the game stores its text and what each glyph is.
// No text of the game's own: that comes from the player's ROM.
std::wstring TmapPath(const std::string &game)
{
	return TranslateDir() + L"\\tmap\\" + FromUtf8(game) + L".tmap";
}

void SetScanStatus(const std::wstring &text, bool osd)
{
	{
		std::lock_guard<std::mutex> lock(g_lock);
		g_scan_status = text;
	}
	if (osd)
		PostStatus(ST_SCAN, text);
}

// A dakuten or handakuten drawn as a glyph of its own joins the kana before it.
std::wstring JoinMarks(const std::wstring &in)
{
	static const wchar_t kVoiced[] = { 0x304B, 0x304D, 0x304F, 0x3051, 0x3053, 0x3055, 0x3057, 0x3059, 0x305B, 0x305D,
	                                   0x305F, 0x3061, 0x3064, 0x3066, 0x3068, 0x306F, 0x3072, 0x3075, 0x3078, 0x307B, 0 };
	static const wchar_t kSemi[] = { 0x306F, 0x3072, 0x3075, 0x3078, 0x307B, 0 };
	std::wstring out;
	for (wchar_t c : in)
	{
		const bool voiced = c == 0x309B || c == 0x3099 || c == 0xFF9E, semi = c == 0x309C || c == 0x309A || c == 0xFF9F;
		if ((voiced || semi) && !out.empty())
		{
			wchar_t &b = out.back();
			const wchar_t hira = b >= 0x30A1 && b <= 0x30F6 ? (wchar_t)(b - 0x60) : b;   // katakana sits 0x60 above
			if (hira && voiced && wcschr(kVoiced, hira))
			{
				b++;
				continue;
			}
			if (hira && semi && wcschr(kSemi, hira))
			{
				b += 2;
				continue;
			}
			if (voiced && (b == 0x3046 || b == 0x30A6))   // u: vu
			{
				b = b == 0x3046 ? 0x3094 : 0x30F4;
				continue;
			}
		}
		out.push_back(c);
	}
	return out;
}

std::string ScanText(const S9xTr::ScanPage &p)
{
	std::wstring w;
	int value = 0;
	for (uint32 c : p.codes)
	{
		if (c == S9xTr::kScanLine)
		{
			if (!w.empty() && w.back() != L'\n')
				w += L'\n';
		}
		else if (c == S9xTr::kScanValue)
			w += L"{" + std::to_wstring(++value) + L"}";
		else
		{
			auto it = g_scan.chars.find(g_scan.rules.Key(c));
			w += it == g_scan.chars.end() ? std::wstring(1, (wchar_t)0x3013) : FromUtf8(it->second);   // 〓: not read
		}
	}
	w = JoinMarks(w);
	// Lines padded with blanks to their width: the padding goes.
	for (size_t at; (at = w.find(L" \n")) != std::wstring::npos;)
		w.erase(at, 1);
	while (!w.empty() && iswspace(w.back()))
		w.pop_back();
	size_t lead = 0;
	while (lead < w.size() && iswspace(w[lead]))
		lead++;
	w.erase(0, lead);
	int letters = 0;
	for (wchar_t c : w)
		letters += !iswspace(c) && !iswpunct(c) && c != 0x3013;
	return letters >= 2 ? ToUtf8(w) : std::string();
}

// The text map, and the text it gives (for a look at what was read; not shared).
void ScanSave(const std::string &title)
{
	if (g_scan.game.empty())
		return;
	std::string text = "# " + title + " (" + g_scan.game + ")\n" + g_scan.rules.Save();
	for (const auto &c : g_scan.chars)
	{
		char key[16];
		snprintf(key, sizeof(key), "%x", c.first);
		text += std::string("char\t") + key + "\t" + Escape(c.second) + "\n";
	}
	CreateDirectoryW(TranslateDir().c_str(), NULL);
	CreateDirectoryW((TranslateDir() + L"\\tmap").c_str(), NULL);
	if (FILE *f = _wfopen(TmapPath(g_scan.game).c_str(), L"wb"))
	{
		fwrite(text.data(), 1, text.size(), f);
		fclose(f);
	}
	CreateDirectoryW((TranslateDir() + L"\\cache").c_str(), NULL);
	if (FILE *f = _wfopen((TranslateDir() + L"\\cache\\" + FromUtf8(g_scan.game) + L"_script.txt").c_str(), L"wb"))
	{
		for (size_t i = 0; i < g_scan.pages.size(); i++)
			if (!g_scan.texts[i].empty())
				fprintf(f, "## %06x\n%s\n\n", g_scan.pages[i].start, g_scan.texts[i].c_str());
		fclose(f);
	}
}

// Pages from the ROM, their text from the glyphs read so far.
void ScanDecode()
{
	g_scan.pages = S9xTr::ScanRom(g_scan.rules, g_scan.rom.data(), g_scan.rom.size());
	g_scan.cells.clear();
	if (g_scan.rules.font == S9xTr::ScanRules::FONT_PICS)
		g_scan.rules.CellWidths(g_scan.cells, 0x10000);
	g_scan.texts.clear();
	bool unread = false;
	for (const S9xTr::ScanPage &p : g_scan.pages)
	{
		for (uint32 c : p.codes)
			unread |= c != S9xTr::kScanLine && c != S9xTr::kScanValue && !g_scan.chars.count(g_scan.rules.Key(c));
		g_scan.texts.push_back(ScanText(p));
	}
	g_scan.step = g_scan.pages.empty() ? ScanState::NONE : unread ? ScanState::FONT : ScanState::READY;
}

// The game's text map, when the game changes.
void ScanLoad(const WorkerConfig &wc)
{
	if (g_scan.game == wc.game_key)
		return;
	g_scan = ScanState();
	g_scan.game = wc.game_key;
	S9xTr::TheScanner().Track(NULL);
	SetScanStatus(std::wstring(), false);
	PostNotify(TRN_SCAN_DONE);   // a scan of the game before is over: never left paused
	char crc[16];
	snprintf(crc, sizeof(crc), "%08X", Memory.ROMCRC32);
	if (wc.game_key.empty() || wc.game_key != crc || Settings.SuperGameBoy || Settings.SGB_BIOSModeActive)
		return;
	std::string text;
	if (FILE *f = _wfopen(TmapPath(wc.game_key).c_str(), L"rb"))
	{
		char buf[4096];
		for (size_t n; (n = fread(buf, 1, sizeof(buf), f)) > 0;)
			text.append(buf, n);
		fclose(f);
	}
	if (text.empty() || !g_scan.rules.Load(text))
		return;
	size_t from = 0;
	while (from < text.size())
	{
		size_t nl = text.find('\n', from);
		if (nl == std::string::npos)
			nl = text.size();
		const std::vector<std::string> fl = SplitTabs(text.substr(from, nl - from));
		if (fl.size() == 3 && fl[0] == "char")
			g_scan.chars[(uint32)strtoul(fl[1].c_str(), NULL, 16)] = Unescape(fl[2]);
		from = nl + 1;
	}
	g_scan.rom.assign(Memory.ROM, Memory.ROM + Memory.CalculatedSize);
	ScanDecode();
	if (g_scan.step == ScanState::NONE)
		return;
	g_scan.step = ScanState::READY;   // glyphs never read stay 〓
	S9xTr::TheScanner().Track(&g_scan.rules);
	wchar_t buf[160];
	swprintf(buf, 160, _L(TEXT("Translate: this game's text map is loaded (%d pages).")), (int)g_scan.pages.size());
	SetScanStatus(buf, true);
}

// A sheet of glyphs, black on white, for reading the font. Numbered: each glyph has
// its number above it (a model answers by number, so one it skips costs nothing else).
// Not numbered: rows of glyphs, for Windows OCR.
struct Sheet
{
	std::vector<uint8> rgb;
	int w = 0, h = 0;
	std::vector<std::vector<uint32>> rows;   // the codes drawn, row by row
	std::vector<uint32> codes;               // the same, in number order (1 first)
};

Sheet MakeSheet(const std::vector<uint32> &codes, size_t from, size_t count, int per_row, bool numbered)
{
	Sheet sh;
	std::vector<uint8> ink;
	int gw = 8, gh = 8;   // the largest glyph (a font of pictures has kana and kanji sizes)
	for (size_t i = from; i < codes.size() && i < from + count; i++)
	{
		int w, h;
		if (g_scan.rules.Draw(g_scan.rom.data(), g_scan.rom.size(), codes[i], ink, w, h))
		{
			gw = std::max(gw, w);
			gh = std::max(gh, h);
		}
	}
	const int scale = std::max(2, 48 / std::max(gw, gh)), label = numbered ? 22 : 0;
	const int cw = gw * scale + (numbered ? 24 : 16), ch = gh * scale + label + (numbered ? 20 : 16);
	for (size_t i = from; i < codes.size() && i < from + count; i++)
	{
		if ((i - from) % per_row == 0)
			sh.rows.emplace_back();
		sh.rows.back().push_back(codes[i]);
		sh.codes.push_back(codes[i]);
	}
	sh.w = per_row * cw + 16;
	sh.h = (int)sh.rows.size() * ch + 8;
	sh.rgb.assign((size_t)sh.w * sh.h * 3, 0xFF);
	int n = 0;
	for (size_t r = 0; r < sh.rows.size(); r++)
		for (size_t k = 0; k < sh.rows[r].size(); k++)
		{
			n++;
			const int ox = (int)k * cw + 12, oy = (int)r * ch + 8;
			S9xTr::TextMask m;
			if (numbered && Rasterize(std::to_string(n), 16, cw - 4, 1, 1, false, 0, L"Arial", m))
				for (int y = 0; y < m.h; y++)
					for (int x = 0; x < m.w; x++)
					{
						const int sx = ox + x, sy = oy + y;
						if (m.ink[(size_t)y * m.w + x] && sx < sh.w && sy < sh.h)
						{
							uint8 *p = &sh.rgb[((size_t)sy * sh.w + sx) * 3];
							p[0] = 0xC0;   // red: not part of the glyph
							p[1] = p[2] = 0;
						}
					}
			int w, h;
			if (!g_scan.rules.Draw(g_scan.rom.data(), g_scan.rom.size(), sh.rows[r][k], ink, w, h))
				continue;
			for (int y = 0; y < h * scale; y++)
				for (int x = 0; x < w * scale; x++)
					if (ink[(size_t)(y / scale) * w + x / scale] && ox + x < sh.w && oy + label + y < sh.h)
						memset(&sh.rgb[((size_t)(oy + label + y) * sh.w + ox + x) * 3], 0, 3);
		}
	return sh;
}

// A glyph is one character: a reading of more (a neighbour taken in) is no reading.
// A kana with its mark counts as one.
bool OneChar(const std::string &read, std::string &out)
{
	std::wstring t;
	for (wchar_t c : FromUtf8(read))
		if (!iswspace(c))
			t += c;
	t = JoinMarks(t);
	if (t.size() > 1 && !(t.size() == 2 && t[0] >= 0xD800 && t[0] <= 0xDBFF))
		return false;
	out = ToUtf8(t);
	return true;
}

void TakeChar(uint32 code, const std::string &read)
{
	std::string c;
	if (OneChar(read, c))
		g_scan.sheet[g_scan.rules.Key(code)] = c;
}

// The characters of a row as read (Windows OCR): one per glyph, or false.
bool TakeRow(const Sheet &sh, size_t row, const std::vector<std::string> &read)
{
	if (row >= sh.rows.size() || read.size() != sh.rows[row].size())
		return false;
	for (size_t k = 0; k < read.size(); k++)
		TakeChar(sh.rows[row][k], read[k]);
	return true;
}

bool ReadSheetWithVision(const WorkerConfig &wc, const Sheet &sh, std::wstring &err)
{
	const std::string src = LanguageClause(wc);
	const std::string prompt = "This picture shows " + std::to_string(sh.codes.size()) +
	                           " characters from a video game's font, black on white" +
	                           (src.empty() ? std::string() : ", from a game in " + src) +
	                           ", each with its number in red above it. For every number give the character drawn under it "
	                           "(a kana, kanji, letter, digit or punctuation mark), exactly as drawn. Write \"\" for one that "
	                           "is empty or isn't a character.";
	const std::string schema =
		"{\"type\":\"object\",\"properties\":{\"cells\":{\"type\":\"array\",\"items\":{\"type\":\"object\",\"properties\":"
		"{\"n\":{\"type\":\"integer\"},\"c\":{\"type\":\"string\"}},\"required\":[\"n\",\"c\"]}}},\"required\":[\"cells\"]}";
	const std::string content = "[" + ImagePart(sh.rgb, sh.w, sh.h) + ",{\"type\":\"text\",\"text\":" + JQuote(prompt) + "}]";
	JValue reply;
	if (!Chat(g_server, ChatBody(std::string(), content, schema, (int)std::min<size_t>(2048, 64 + sh.codes.size() * 16)), 120000, reply, err))
		return false;
	const JValue *cells = reply.Get("cells");
	if (!cells || cells->t != JValue::Arr)
		return true;   // out of form: those glyphs stay unread
	for (const JValue &cell : cells->a)
	{
		const JValue *n = cell.Get("n"), *c = cell.Get("c");
		if (n && n->t == JValue::Num && c && c->t == JValue::Str && n->n >= 1 && n->n <= (double)sh.codes.size())
			TakeChar(sh.codes[(size_t)n->n - 1], c->s);
	}
	return true;
}

void ToBgra(const Sheet &sh, std::vector<uint8> &bgra)
{
	bgra.resize((size_t)sh.w * sh.h * 4);
	for (size_t i = 0; i < (size_t)sh.w * sh.h; i++)
	{
		bgra[i * 4] = sh.rgb[i * 3 + 2];
		bgra[i * 4 + 1] = sh.rgb[i * 3 + 1];
		bgra[i * 4 + 2] = sh.rgb[i * 3];
		bgra[i * 4 + 3] = 255;
	}
}

// Windows OCR, a row at a time: kept only when it reads one character per glyph.
void ReadSheetWithOcr(const WorkerConfig &wc, const std::vector<uint32> &codes)
{
	const wchar_t *tag = OcrTagFor(wc.source_code.c_str());
	if (!tag || !OcrHasLanguage(tag))
		return;
	for (size_t from = 0; from < codes.size(); from += 10)
	{
		const Sheet sh = MakeSheet(codes, from, 10, 10, false);
		std::vector<uint8> bgra;
		ToBgra(sh, bgra);
		std::vector<OcrLine> lines;
		std::wstring err;
		if (!OcrRecognize(bgra.data(), sh.w, sh.h, tag, lines, err))
			continue;
		std::vector<std::string> read;
		for (const OcrLine &l : lines)
			for (const std::string &word : l.word_text)
				for (wchar_t c : FromUtf8(word))
					if (!iswspace(c))
						read.push_back(ToUtf8(std::wstring(1, c)));
		TakeRow(sh, 0, read);
	}
}

// Readings compared: full-width letters, digits and signs as their narrow forms.
wchar_t NarrowChar(wchar_t c)
{
	return c >= 0xFF01 && c <= 0xFF5E ? (wchar_t)(c - 0xFEE0) : c == 0x3000 ? L' ' : c;
}

// A voiced kana as its kana and mark: for games that draw the marks as glyphs of their own.
std::wstring SplitMarks(const std::wstring &in)
{
	static const wchar_t kBase[] = { 0x304B, 0x304D, 0x304F, 0x3051, 0x3053, 0x3055, 0x3057, 0x3059, 0x305B, 0x305D,
	                                 0x305F, 0x3061, 0x3064, 0x3066, 0x3068, 0x306F, 0x3072, 0x3075, 0x3078, 0x307B };
	std::wstring out;
	for (wchar_t c : in)
	{
		const int hira = c >= 0x30A1 && c <= 0x30F6 ? c - 0x60 : c;
		int step = 0;
		for (wchar_t b : kBase)
			if (hira == b + 1)
				step = 1;
			else if (b >= 0x306F && hira == b + 2)
				step = 2;
		if (c == 0x30F4)
			out += std::wstring{ (wchar_t)0x30A6, (wchar_t)0x309B };
		else if (step)
			out += std::wstring{ (wchar_t)(c - step), (wchar_t)(step == 1 ? 0x309B : 0x309C) };
		else
			out += c;
	}
	return out;
}

// Lines of the script drawn in the game's font, black on white: numbered in red down
// the left for the vision model, or one alone for Windows OCR.
Sheet MakeLineSheet(const std::vector<const std::vector<uint32> *> &lines, bool numbered)
{
	Sheet sh;
	std::vector<uint8> ink;
	// Glyphs may differ in size (kana and kanji): each takes its own width, lines the tallest.
	int gw = 8, gh = 8;
	std::vector<int> widths(lines.size(), 0);
	for (size_t i = 0; i < lines.size(); i++)
		for (uint32 c : *lines[i])
		{
			int w = 8, h = 8;
			g_scan.rules.Draw(g_scan.rom.data(), g_scan.rom.size(), c, ink, w, h);
			gw = std::max(gw, w);
			gh = std::max(gh, h);
			widths[i] += w;
		}
	const int scale = std::max(1, 32 / std::max(gw, gh)), margin = numbered ? 48 : 16;
	const int lh = gh * scale + 12;
	int longest = 8;
	for (size_t i = 0; i < lines.size(); i++)
		longest = std::max(longest, widths[i] * scale + (int)lines[i]->size() * 2);
	sh.w = margin + longest + 16;
	sh.h = (int)lines.size() * lh + 8;
	sh.rgb.assign((size_t)sh.w * sh.h * 3, 0xFF);
	for (size_t i = 0; i < lines.size(); i++)
	{
		const int y0 = 4 + (int)i * lh;
		S9xTr::TextMask m;
		if (numbered && Rasterize(std::to_string(i + 1), 16, margin - 8, 1, 1, false, 0, L"Arial", m))
			for (int y = 0; y < m.h; y++)
				for (int x = 0; x < m.w; x++)
				{
					const int sx = 6 + x, sy = y0 + (lh - m.h) / 2 + y;
					if (m.ink[(size_t)y * m.w + x] && sx < sh.w && sy >= 0 && sy < sh.h)
					{
						uint8 *p = &sh.rgb[((size_t)sy * sh.w + sx) * 3];
						p[0] = 0xC0;   // red: not part of the text
						p[1] = p[2] = 0;
					}
				}
		int ox = margin;
		for (size_t k = 0; k < lines[i]->size(); k++)
		{
			int w = 8, h;
			const bool drawn = g_scan.rules.Draw(g_scan.rom.data(), g_scan.rom.size(), (*lines[i])[k], ink, w, h);
			const int at = ox, oy = y0 + 6;
			ox += w * scale + 2;
			if (!drawn)
				continue;
			for (int y = 0; y < h * scale; y++)
				for (int x = 0; x < w * scale; x++)
					if (ink[(size_t)(y / scale) * w + x / scale] && at + x < sh.w && oy + y < sh.h)
						memset(&sh.rgb[((size_t)(oy + y) * sh.w + at + x) * 3], 0, 3);
		}
	}
	return sh;
}

// A line's glyphs (keys) against a reading of it: the pairs to vote with, and in agree
// how many match the glyphs' lone readings. The same count goes glyph for glyph; else an
// edit-distance alignment, a pair kept only inside a gap-free stretch whose two ends match
// (or are the line's ends): a slip between those would pair the wrong glyphs.
std::vector<std::pair<uint32, wchar_t>> AlignLine(const std::vector<uint32> &keys, const std::wstring &text, int &agree)
{
	std::wstring b;
	for (wchar_t c : text)
		if (!iswspace(c))
			b += NarrowChar(c);
	if (b.size() < keys.size())
	{
		const std::wstring split = SplitMarks(b);
		if (split.size() == keys.size())
			b = split;
	}
	const size_t n = keys.size(), m = b.size();
	std::vector<wchar_t> g(n, 0);
	for (size_t i = 0; i < n; i++)
	{
		auto it = g_scan.sheet.find(keys[i]);
		const std::wstring w = it != g_scan.sheet.end() ? FromUtf8(it->second) : std::wstring();
		g[i] = w.size() == 1 ? NarrowChar(w[0]) : 0;
	}
	auto same = [&](size_t i, size_t j) { return g[i] && g[i] == b[j]; };
	std::vector<std::pair<uint32, wchar_t>> out;
	agree = 0;
	if (n == m)
	{
		for (size_t i = 0; i < n; i++)
		{
			out.push_back({ keys[i], b[i] });
			agree += same(i, i);
		}
		return out;
	}
	std::vector<int> D((n + 1) * (m + 1));
	auto d = [&](size_t i, size_t j) -> int & { return D[i * (m + 1) + j]; };
	for (size_t i = 0; i <= n; i++)
		d(i, 0) = (int)i;
	for (size_t j = 0; j <= m; j++)
		d(0, j) = (int)j;
	for (size_t i = 1; i <= n; i++)
		for (size_t j = 1; j <= m; j++)
			d(i, j) = std::min(d(i - 1, j - 1) + (same(i - 1, j - 1) ? 0 : 1), std::min(d(i - 1, j), d(i, j - 1)) + 1);
	std::vector<std::pair<int, int>> path;   // glyph, character; -1 = a gap
	for (size_t i = n, j = m; i > 0 || j > 0;)
	{
		if (i > 0 && j > 0 && d(i, j) == d(i - 1, j - 1) + (same(i - 1, j - 1) ? 0 : 1))
		{
			path.push_back({ (int)--i, (int)--j });
		}
		else if (i > 0 && d(i, j) == d(i - 1, j) + 1)
			path.push_back({ (int)--i, -1 });
		else
			path.push_back({ -1, (int)--j });
	}
	std::reverse(path.begin(), path.end());
	std::vector<std::pair<int, int>> run;
	auto flush = [&] {
		if (!run.empty())
		{
			const std::pair<int, int> &f = run.front(), &l = run.back();
			const bool lo = (f.first == 0 && f.second == 0) || same(f.first, f.second);
			const bool hi = (l.first == (int)n - 1 && l.second == (int)m - 1) || same(l.first, l.second);
			if (lo && hi)
				for (const std::pair<int, int> &p : run)
					out.push_back({ keys[p.first], b[p.second] });
		}
		run.clear();
	};
	for (const std::pair<int, int> &p : path)
		if (p.first < 0 || p.second < 0)
			flush();
		else
		{
			run.push_back(p);
			agree += same(p.first, p.second);
		}
	flush();
	return out;
}

// The script's own lines read as text: words in context are read better than lone glyphs
// (っ/つ, ベ/ペ, 雰/雲). Lines bringing the least-voted glyphs go first. Each reading goes
// to the line of its picture it agrees with most (a model's numbers slip) and votes for
// what each of that line's glyphs is.
void ReadScriptLines(const WorkerConfig &wc, bool vision, const std::unordered_set<uint32> &letters)
{
	const wchar_t *tag = OcrTagFor(wc.source_code.c_str());
	const bool ocr = !vision && tag && OcrHasLanguage(tag);
	if (!vision && !ocr)
		return;
	struct Line
	{
		std::vector<uint32> codes, keys, distinct;   // drawn; its letters; those once each
	};
	std::vector<Line> lines;
	for (const S9xTr::ScanPage &p : g_scan.pages)
	{
		Line cur;
		auto end_line = [&] {
			if (cur.keys.size() >= 3)
			{
				cur.distinct = cur.keys;
				std::sort(cur.distinct.begin(), cur.distinct.end());
				cur.distinct.erase(std::unique(cur.distinct.begin(), cur.distinct.end()), cur.distinct.end());
				lines.push_back(std::move(cur));
			}
			cur = Line();
		};
		for (uint32 c : p.codes)
		{
			if (c == S9xTr::kScanLine || cur.codes.size() >= 32)
				end_line();
			if (c == S9xTr::kScanLine || c == S9xTr::kScanValue)
				continue;
			cur.codes.push_back(c);
			if (letters.count(g_scan.rules.Key(c)))
				cur.keys.push_back(g_scan.rules.Key(c));
		}
		end_line();
	}
	const size_t kMaxLines = 160;
	std::unordered_map<uint32, int> votes_for;
	std::vector<const Line *> picked;
	std::vector<uint8> used(lines.size(), 0);
	while (picked.size() < kMaxLines)
	{
		int best = -1;
		double best_v = 0;
		for (size_t i = 0; i < lines.size(); i++)
		{
			if (used[i])
				continue;
			double v = 0;
			bool needed = false;
			for (uint32 k : lines[i].distinct)
			{
				const int n = votes_for[k];
				v += 1.0 / (1 + n);
				needed |= n < 3;
			}
			if (needed && v > best_v)
			{
				best_v = v;
				best = (int)i;
			}
		}
		if (best < 0)
			break;
		used[best] = 1;
		picked.push_back(&lines[best]);
		for (uint32 k : lines[best].keys)
			votes_for[k]++;
	}

	const size_t per = vision ? 8 : 1;
	const std::string src = LanguageClause(wc);
	const std::string schema =
		"{\"type\":\"object\",\"properties\":{\"lines\":{\"type\":\"array\",\"items\":{\"type\":\"object\",\"properties\":"
		"{\"n\":{\"type\":\"integer\"},\"text\":{\"type\":\"string\"}},\"required\":[\"n\",\"text\"]}}},\"required\":[\"lines\"]}";
	for (size_t from = 0; from < picked.size() && !g_quit && !g_scan_cancel; from += per)
	{
		g_scan_progress = 850 + (int)(from * 120 / picked.size());
		wchar_t buf[200];
		swprintf(buf, 200, _L(TEXT("Scan Game: checking the font against the game's lines (%d%%)...")), g_scan_progress.load() / 10);
		SetScanStatus(buf, true);
		std::vector<const Line *> group(picked.begin() + from, picked.begin() + std::min(picked.size(), from + per));
		std::vector<const std::vector<uint32> *> drawn;
		size_t glyphs = 0;
		for (const Line *l : group)
		{
			drawn.push_back(&l->codes);
			glyphs += l->codes.size();
		}
		const Sheet sh = MakeLineSheet(drawn, vision);
		std::vector<std::pair<int, std::wstring>> read;   // the number given (0: none), the text
		if (vision)
		{
			const std::string prompt = "This picture shows " + std::to_string(group.size()) + " numbered lines of text from a video game" +
			                           (src.empty() ? std::string() : " in " + src) +
			                           ", black on white, each with its number in red on the left. For every number give the text of "
			                           "that line exactly as written, character for character; don't correct or translate it.";
			const std::string content = "[" + ImagePart(sh.rgb, sh.w, sh.h) + ",{\"type\":\"text\",\"text\":" + JQuote(prompt) + "}]";
			JValue reply;
			std::wstring err;
			if (!Chat(g_server, ChatBody(std::string(), content, schema, (int)std::min<size_t>(2048, 64 + glyphs * 4)), 120000, reply, err))
			{
				if (!g_scan_cancel)
					SetScanStatus(L"Scan Game: " + err, true);
				return;
			}
			const JValue *ls = reply.Get("lines");
			if (ls && ls->t == JValue::Arr)
				for (const JValue &it : ls->a)
				{
					const JValue *n = it.Get("n"), *t = it.Get("text");
					if (t && t->t == JValue::Str)
						read.push_back({ n && n->t == JValue::Num ? (int)n->n : 0, FromUtf8(t->s) });
				}
		}
		else
		{
			std::vector<uint8> bgra;
			ToBgra(sh, bgra);
			std::vector<OcrLine> ol;
			std::wstring err, text;
			if (OcrRecognize(bgra.data(), sh.w, sh.h, tag, ol, err))
				for (const OcrLine &l : ol)
					for (const std::string &word : l.word_text)
						text += FromUtf8(word);
			read.push_back({ 1, text });
		}
		struct Fit
		{
			double score;
			size_t line, item;
			std::vector<std::pair<uint32, wchar_t>> pairs;
		};
		std::vector<Fit> fits;
		for (size_t t = 0; t < read.size(); t++)
			for (size_t li = 0; li < group.size(); li++)
			{
				int agree = 0;
				std::vector<std::pair<uint32, wchar_t>> pairs = AlignLine(group[li]->keys, read[t].second, agree);
				const size_t n = group[li]->keys.size();
				size_t known = 0;
				for (uint32 k : group[li]->keys)
				{
					auto it = g_scan.sheet.find(k);
					known += it != g_scan.sheet.end() && !it->second.empty();
				}
				// Agreeing with the lone readings is how a reading finds its line. With too few
				// of those, its number (or a picture of one line) does, glyph for glyph only.
				bool ok = agree * 2 >= (int)n;
				if (!ok && known * 2 < n && (group.size() == 1 || read[t].first == (int)li + 1))
					ok = pairs.size() == n;
				if (ok)
					fits.push_back({ (double)agree / std::max<size_t>(1, n), li, t, std::move(pairs) });
			}
		std::stable_sort(fits.begin(), fits.end(), [](const Fit &a, const Fit &b) { return a.score > b.score; });
		std::vector<uint8> line_used(group.size(), 0), item_used(read.size(), 0);
		for (const Fit &f : fits)
		{
			if (line_used[f.line] || item_used[f.item])
				continue;
			line_used[f.line] = item_used[f.item] = 1;
			for (const std::pair<uint32, wchar_t> &p : f.pairs)
				g_scan.votes[p.first][p.second]++;
		}
	}
}

// What each glyph is, from its lone reading and the line votes (a vote counts a little
// more: words in context beat a lone glyph). Two glyphs are rarely one character: one whose
// pick a better-backed glyph already has takes its next candidate; with none and little
// behind it, it stays unread, and its pages are read off the screen instead.
void DecideFont(const std::vector<uint32> &keys)
{
	struct Choice
	{
		uint32 key;
		std::vector<std::pair<double, std::wstring>> cands;   // best first
	};
	std::vector<Choice> all;
	for (uint32 k : keys)
	{
		std::map<std::wstring, double> s;
		auto sh = g_scan.sheet.find(k);
		if (sh != g_scan.sheet.end())
		{
			std::wstring w = FromUtf8(sh->second);
			if (w.size() == 1)
				w[0] = NarrowChar(w[0]);
			s[w] += w.empty() ? 0.5 : 1.0;   // "not a character" gives way to any line vote
		}
		auto v = g_scan.votes.find(k);
		if (v != g_scan.votes.end())
			for (const auto &kv : v->second)
				s[std::wstring(1, kv.first)] += 1.1 * kv.second;
		if (s.empty())
			continue;
		Choice c;
		c.key = k;
		for (const auto &kv : s)
			c.cands.push_back({ kv.second, kv.first });
		std::stable_sort(c.cands.begin(), c.cands.end(), [](const std::pair<double, std::wstring> &a, const std::pair<double, std::wstring> &b) {
			return a.first > b.first;
		});
		all.push_back(std::move(c));
	}
	// Best backed first; keys come most used first, so that breaks ties.
	std::stable_sort(all.begin(), all.end(), [](const Choice &a, const Choice &b) { return a.cands[0].first > b.cands[0].first; });
	std::set<std::wstring> owned;
	for (const Choice &c : all)
	{
		std::wstring pick = c.cands[0].second;
		const double score = c.cands[0].first;
		if (pick.empty() && score < 1)
			continue;   // "not a character" from the lone reading alone: unread, not dropped from the text
		if (pick.size() == 1 && !iswspace(pick[0]) && owned.count(pick) && score < 2.5)
		{
			const std::wstring *alt = NULL;
			for (const auto &cd : c.cands)
				if (cd.second != pick && !cd.second.empty() && !owned.count(cd.second))
				{
					alt = &cd.second;
					break;
				}
			if (alt)
				pick = *alt;
			else if (score < 2)
				continue;   // unread
		}
		owned.insert(pick);
		g_scan.chars[c.key] = ToUtf8(pick);
	}
}

// Reads every glyph the script uses: alone on numbered sheets (the vision model, else
// Windows OCR), then checked against whole lines of the script.
void ScanReadFont(const WorkerConfig &wc)
{
	std::unordered_map<uint32, std::pair<int, uint32>> uses;   // key -> uses, a code
	for (const S9xTr::ScanPage &p : g_scan.pages)
		for (uint32 c : p.codes)
			if (c != S9xTr::kScanLine && c != S9xTr::kScanValue && !g_scan.chars.count(g_scan.rules.Key(c)))
			{
				auto &u = uses[g_scan.rules.Key(c)];
				u.first++;
				u.second = c;
			}
	std::vector<std::pair<int, uint32>> order;
	std::vector<uint8> ink;
	for (const auto &u : uses)
	{
		int w, h;
		if (!g_scan.rules.Draw(g_scan.rom.data(), g_scan.rom.size(), u.second.second, ink, w, h))
			g_scan.chars[u.first] = std::string();
		else if (std::find(ink.begin(), ink.end(), 1) == ink.end())
			g_scan.chars[u.first] = " ";   // a blank glyph: a space
		else
			order.push_back(u.second);
	}
	std::sort(order.rbegin(), order.rend());
	std::vector<uint32> codes, keys;
	std::unordered_set<uint32> letters;
	for (const auto &o : order)
	{
		codes.push_back(o.second);
		keys.push_back(g_scan.rules.Key(o.second));
		letters.insert(keys.back());
	}
	if (codes.empty())
		return;

	const ModelInfo *m = FindModel(wc.cfg.Model);
	const RuntimeInfo *rt = FindRuntime(wc.cfg.Runtime);
	bool vision = m && ModelInstalled(*m) && rt && RuntimeInstalled(*rt) && DetectHardware().os64;
	if (vision)
	{
		WorkerConfig v = wc;
		v.cfg.Reader = TR_READER_VISION_BOXES;
		v.cfg.Translator[0] = 0;
		vision = EnsureServer(v);
	}
	// 40% of the bar went to finding the text; the font is the rest. Sheets of 30
	// numbered glyphs, then what's left on sheets of 8 (easier for a small model).
	auto unread = [&] {
		std::vector<uint32> left;
		for (uint32 c : codes)
			if (!g_scan.sheet.count(g_scan.rules.Key(c)))
				left.push_back(c);
		return left;
	};
	for (int pass = 0; pass < 2 && vision; pass++)
	{
		const std::vector<uint32> todo = pass ? unread() : codes;
		const size_t per_sheet = pass ? 8 : 30;
		const int cols = pass ? 4 : 6, lo = pass ? 800 : 400, span = pass ? 50 : 400;
		for (size_t from = 0; vision && from < todo.size() && !g_quit && !g_scan_cancel; from += per_sheet)
		{
			g_scan_progress = lo + (int)(from * span / todo.size());
			wchar_t buf[200];
			swprintf(buf, 200, _L(TEXT("Scan Game: reading the game's font, %d of %d letters (%d%%)...")),
			         (int)(codes.size() - unread().size()), (int)codes.size(), g_scan_progress.load() / 10);
			SetScanStatus(buf, true);
			const Sheet sh = MakeSheet(todo, from, per_sheet, cols, true);
			std::wstring err;
			if (!ReadSheetWithVision(wc, sh, err) && !g_scan_cancel)
			{
				SetScanStatus(L"Scan Game: " + err, true);
				vision = false;
			}
		}
	}
	// What the model left, or no model at all: Windows OCR.
	const std::vector<uint32> left = unread();
	if (!left.empty() && !g_scan_cancel)
	{
		g_scan_progress = 850;
		SetScanStatus(_L(TEXT("Scan Game: reading the rest of the font with Windows OCR...")), true);
		ReadSheetWithOcr(wc, left);
	}
	if (!g_scan_cancel)
		ReadScriptLines(wc, vision, letters);
	DecideFont(keys);
}

// The story so far for translating page `page`: the pages before it in the script (its
// order is mostly the story's) with their translations, in place of the last lines shown.
void ScriptContext(size_t page)
{
	g_context.clear();
	size_t chars = 0;
	for (size_t i = std::min(page, g_scan.texts.size()); i-- > 0 && g_context.size() < 8 && chars < 1500;)
	{
		const std::string &t = g_scan.texts[i];
		if (t.empty() || t.find("\xE3\x80\x93") != std::string::npos)
			continue;
		auto c = g_cache.text.find("s|" + t);
		g_context.push_front({ t, c != g_cache.text.end() ? c->second : std::string() });
		chars += t.size() + (c != g_cache.text.end() ? c->second.size() : 0);
	}
}

// The script translated ahead in its own order, a few pages at a time between screens
// (the game goes on): each with the pages before it as context, so names and the story
// carry over. True while pages are left.
bool ScanAhead(const WorkerConfig &wc)
{
	const Plan plan = MakePlan(wc.cfg);
	std::vector<Block> blocks;
	while (g_scan.ahead < g_scan.pages.size() && blocks.size() < 3)
	{
		const size_t i = g_scan.ahead++;
		const std::string &t = i < g_scan.texts.size() ? g_scan.texts[i] : std::string();
		if (t.empty() || t.find("\xE3\x80\x93") != std::string::npos || g_cache.text.count("s|" + t))
			continue;
		Block b;
		b.source = t;
		b.from_scan = true;
		b.scan_page = (int)i;
		blocks.push_back(std::move(b));
	}
	if (!blocks.empty())
	{
		std::vector<Block *> todo;
		for (Block &b : blocks)
			todo.push_back(&b);
		const std::deque<std::pair<std::string, std::string>> shown = g_context;
		ScriptContext((size_t)blocks[0].scan_page);
		std::wstring err;
		const bool ok = plan.packs ? TranslateWithPacks(wc, todo, err) : TranslateTexts(plan.split ? g_server2 : g_server, wc, todo, err);
		g_context = shown;
		if (!ok)
		{
			g_scan.ahead = g_scan.pages.size();   // pages are translated as they show instead
			SetScanStatus(_L(TEXT("Scan complete; translating ahead stopped: ")) + err, false);
			return false;
		}
		for (const Block &b : blocks)
			if (b.done && !b.translation.empty() && !SameText(b.translation, b.source))
				g_cache.AddText("s|" + b.source, b.translation);
	}
	wchar_t buf[200];
	if (g_scan.ahead < g_scan.pages.size())
		swprintf(buf, 200, _L(TEXT("Scan complete: %d pages of text; translating ahead, %d%%...")), (int)g_scan.pages.size(),
		         (int)(g_scan.ahead * 100 / g_scan.pages.size()));
	else
		swprintf(buf, 200, _L(TEXT("Scan complete: %d pages of text, translated.")), (int)g_scan.pages.size());
	SetScanStatus(buf, false);
	return g_scan.ahead < g_scan.pages.size();
}

// One piece of Scan Game's work, the game paused meanwhile; true while some is left.
bool ScanStep(const WorkerConfig &wc)
{
	bool fresh = false;
	{
		std::lock_guard<std::mutex> lock(g_lock);
		if (g_scan_found)
		{
			g_scan_found = false;
			if (g_scan_game == wc.game_key && !wc.game_key.empty())
			{
				g_scan = ScanState();
				g_scan.game = g_scan_game;
				g_scan.rules = std::move(g_scan_rules);
				g_scan.rom = std::move(g_scan_rom);
				fresh = true;
			}
			else
				PostNotify(TRN_SCAN_DONE);   // another game by now
		}
	}
	if (fresh)
	{
		ScanDecode();
		if (g_scan.step == ScanState::NONE)
		{
			SetScanStatus(_L(TEXT("Scan failed: found how the game prints, but no text in its ROM.")), true);
			PostNotify(TRN_SCAN_DONE);
			return false;
		}
		g_scan_progress = 400;
		wchar_t buf[160];
		swprintf(buf, 160, _L(TEXT("Scan Game: found %d pages of text; reading the game's font...")), (int)g_scan.pages.size());
		SetScanStatus(buf, true);
		return true;
	}
	if (g_scan.game == wc.game_key && g_scan.step == ScanState::READY)
		return ScanAhead(wc);
	if (g_scan.game != wc.game_key || g_scan.step != ScanState::FONT)
		return false;

	// The glyphs once, then every page's text: cached, the game goes on.
	ScanReadFont(wc);
	g_scan.texts.clear();
	for (const S9xTr::ScanPage &p : g_scan.pages)
		g_scan.texts.push_back(ScanText(p));
	g_scan.step = ScanState::READY;
	g_scan.rules.vram.clear();   // the font is read: its pictures aren't kept
	std::string title;
	CurrentGameKey(title);
	ScanSave(title);
	S9xTr::TheScanner().Track(&g_scan.rules);
	int pages = 0;
	for (const std::string &t : g_scan.texts)
		pages += !t.empty();
	wchar_t buf[200];
	if (g_scan_cancel)
	{
		swprintf(buf, 200, _L(TEXT("Scan stopped: %d pages of text, glyphs not read yet show as \x3013.")), pages);
		g_scan.ahead = g_scan.pages.size();
	}
	else
		swprintf(buf, 200, _L(TEXT("Scan complete: %d pages of text.")), pages);
	SetScanStatus(buf, true);
	PostNotify(TRN_SCAN_DONE);   // the game goes on; the script is translated ahead meanwhile
	return g_scan.ahead < g_scan.pages.size();
}

// Names and numbers the game printed into a page, where its {1}, {2} are.
std::string FillValues(std::string text, const std::vector<std::string> &values)
{
	for (size_t v = 0; v < 9; v++)
	{
		const std::string tag = "{" + std::to_string(v + 1) + "}";
		for (size_t at; (at = text.find(tag)) != std::string::npos;)
			text.replace(at, tag.size(), v < values.size() ? values[v] : std::string());
	}
	return text;
}

// The page the game's reader is on: its text as stored, the values printed into it, and
// whether the game is still printing it (the reader inside it, and reading lately).
bool ScanPageFor(const S9xTr::Snapshot &s, std::string &text, std::vector<std::string> &values, bool &printing, size_t &index,
                 bool &after)
{
	if (s.scan_pos < 0 || g_scan.step != ScanState::READY || g_scan.texts.empty())
		return false;
	const uint32 pos = (uint32)s.scan_pos;
	auto it = std::upper_bound(g_scan.pages.begin(), g_scan.pages.end(), pos,
	                           [](uint32 v, const S9xTr::ScanPage &p) { return v < p.start; });
	if (it == g_scan.pages.begin())
		return false;
	--it;
	const size_t i = it - g_scan.pages.begin();
	// Just past its end the reader has read on (the next page's opening commands)
	// while the page waits for the player.
	after = pos >= it->end;
	if ((after && pos - it->end >= 32) || i >= g_scan.texts.size() || g_scan.texts[i].empty())
		return false;
	// A reader idle for a second inside a page is waiting there (a pause the scan
	// didn't learn as a page end): what is on screen is all there will be for now.
	printing = !after && pos < it->last && s.scan_idle < 60;
	index = i;
	text = g_scan.texts[i];
	values.clear();
	for (const std::vector<uint32> &keys : s.scan_values)
	{
		std::string value;
		for (uint32 k : keys)
		{
			auto c = g_scan.chars.find(k);
			if (c != g_scan.chars.end())
				value += c->second;
		}
		values.push_back(ToUtf8(JoinMarks(FromUtf8(value))));
	}
	return true;
}

// The size of the game's glyph cell in game pixels, 0 unknown.
void ScanGlyphCell(uint32 code, int &w, int &h)
{
	w = h = 0;
	const S9xTr::ScanRules &r = g_scan.rules;
	if (r.font == S9xTr::ScanRules::FONT_VRAM && !r.cells.empty())
	{
		int r0 = 99, r1 = -1, c0 = 99, c1 = -1;
		for (const S9xTr::ScanCell &c : r.cells)
		{
			r0 = std::min(r0, c.row);
			r1 = std::max(r1, c.row);
			c0 = std::min(c0, c.col);
			c1 = std::max(c1, c.col);
		}
		w = (c1 - c0 + 1) * 8;
		h = (r1 - r0 + 1) * 8;
		return;
	}
	std::vector<uint8> ink;
	if (!r.Draw(g_scan.rom.data(), g_scan.rom.size(), code, ink, w, h))
		w = h = 0;
}

// The page on screen knows what the pixels can't (two lines of square glyphs read as
// columns too, a short page looks like a menu): the box its lines and their lengths
// fit only one way round gets that direction, even lines (each one probed whole) and
// the font's line height, the same for every page. Returns that box, or -1; source:
// the page's text as a block of it is cached (empty when a glyph is unread).
int ScanShape(const S9xTr::Snapshot &s, std::vector<S9xTr::TextBox> &boxes, std::string &source)
{
	std::string text;
	std::vector<std::string> values;
	bool printing = false, after = false;
	size_t index = 0;
	source.clear();
	if (boxes.empty() || !ScanPageFor(s, text, values, printing, index, after) || printing)
		return -1;
	if (text.find("\xE3\x80\x93") == std::string::npos)
		source = FillValues(text, values);
	// Its lines in glyphs (a name or number taken as 4; a picture font's in 8 px cells), the
	// blanks padding a line out not counted.
	std::vector<int> lens(1, 0);
	int pad = 0;
	uint32 first = S9xTr::kScanLine;
	for (uint32 c : g_scan.pages[index].codes)
	{
		if (c == S9xTr::kScanLine)
		{
			lens.back() -= pad;
			pad = 0;
			if (lens.back())
				lens.push_back(0);
			continue;
		}
		const int k = c == S9xTr::kScanValue ? 4 : c < g_scan.cells.size() ? g_scan.cells[c] : 1;
		auto ch = c == S9xTr::kScanValue ? g_scan.chars.end() : g_scan.chars.find(g_scan.rules.Key(c));
		const bool blank = ch != g_scan.chars.end() && ch->second == " ";
		lens.back() += k;
		pad = blank ? pad + k : 0;
		if (first == S9xTr::kScanLine && c != S9xTr::kScanValue && !blank)
			first = c;
	}
	lens.back() -= pad;
	if (!lens.back())
		lens.pop_back();
	if (lens.empty())
		return -1;
	const int n = (int)lens.size();
	int gw = 0, gh = 0;
	if (first != S9xTr::kScanLine)
		ScanGlyphCell(first, gw, gh);
	// In cells, a glyph is as many as its height takes (its advance about the line pitch).
	double longest = *std::max_element(lens.begin(), lens.end());
	if (!g_scan.cells.empty() && gh > 0)
		longest = longest * 8 / gh;
	const int dx = s.geo.dx, dy = s.geo.dy;
	// Rows: a glyph's advance about the line pitch (0.45..1.6 of it), each line but the
	// last a whole glyph cell; columns the same, turned.
	auto fits = [&](const S9xTr::Rect &t, bool vert) {
		const double along = vert ? (double)t.h / dy : (double)t.w / dx, across = vert ? (double)t.w / dx : (double)t.h / dy;
		const double ratio = (along / longest) / (across / n);
		const int cell = vert ? gw : gh;
		return ratio >= 0.45 && ratio <= 1.6 && (cell <= 0 || (across >= (n - 0.25) * cell && across <= n * cell * 3.0));
	};
	int pick = -1, area = 0;
	bool vert = false;
	for (size_t i = 0; i < boxes.size(); i++)
	{
		const S9xTr::Rect &t = boxes[i].text;
		if (boxes[i].lines.empty() || t.w * t.h <= area || !t.Intersects(s.scan_drawn))
			continue;   // only a box the reader drew in (two the same shape: the one it drew)
		const bool rows = fits(t, false), cols = fits(t, true);
		if (rows == cols)
			continue;   // neither, or square (both): the pixels decide
		pick = (int)i;
		area = t.w * t.h;
		vert = cols && !rows;
	}
	if (pick < 0)
		return -1;
	S9xTr::TextBox &b = boxes[pick];
	const S9xTr::Rect t = b.text;
	const int unit = vert ? dx : dy, across = vert ? t.w : t.h;
	int thick = (vert ? gw : gh) * unit;   // a short last line's ink can be less
	if (thick <= 0)
		thick = across / n;
	int pitch = n > 1 ? (across - std::min(thick, across) + (n - 1) / 2) / (n - 1) : thick;
	if (abs(pitch - thick) <= 2 * unit)
		pitch = thick;
	if (pitch < thick * 3 / 4 || pitch > thick * 3)
		pitch = thick = across / n;
	b.vertical = vert;
	b.list = false;
	b.line_h = thick;
	b.line_pitch = pitch;
	b.lines.clear();
	for (int k = 0; k < n; k++)
	{
		const int a0 = std::min(across - 1, k * pitch), a1 = k == n - 1 ? across : std::min(across, (k + 1) * pitch);
		b.lines.push_back(vert ? S9xTr::Rect{ t.Right() - a1, t.y, a1 - a0, t.h } : S9xTr::Rect{ t.x, t.y + a0, t.w, a1 - a0 });
	}
	if (vert)
		std::reverse(b.lines.begin(), b.lines.end());
	return pick;
}

enum { SCAN_SCREEN, SCAN_WAIT, SCAN_PAGE };
int64 g_scan_used_pos = -1;      // the reader's place when a page last went up (worker's)
S9xTr::Rect g_scan_used_rect;    // and the box it went in

// That page as the block of the box where the text changed (translated before, or not
// yet): SCAN_PAGE. SCAN_WAIT while the game is still printing it (wait_at: the box);
// SCAN_SCREEN when the screen is read as without a scan. shaped: ScanShape's box.
int ScanBlock(const S9xTr::Snapshot &s, const std::vector<S9xTr::TextBox> &boxes, int shaped, std::vector<Block> &blocks,
              S9xTr::Rect &wait_at)
{
	std::string text;
	std::vector<std::string> values;
	bool printing = false, after = false;
	size_t index = 0;
	if (boxes.empty() || !ScanPageFor(s, text, values, printing, index, after))
		return SCAN_SCREEN;
	// The page's box is one the reader drew in, its drawing still showing: nothing drawn
	// shows (the screen moved on, or it drew nothing new), the screen is read instead. The
	// one box its shape fits is it until the page has gone up (changed before this look).
	int best = -1, area = 0;
	const bool fits = shaped >= 0 && !boxes[shaped].list && s.scan_pos != g_scan_used_pos;
	if (fits)
		best = shaped;
	for (size_t i = 0; i < boxes.size() && !fits; i++)
	{
		const S9xTr::Rect &t = boxes[i].text;
		if (boxes[i].lines.empty() || boxes[i].list || !(s.forced || s.dirty.Empty() || t.Intersects(s.dirty)) || !t.Intersects(s.scan_drawn))
			continue;
		if (t.w * t.h > area)
		{
			area = t.w * t.h;
			best = (int)i;
		}
	}
	if (best < 0)
		return SCAN_SCREEN;
	// Half printed, it would be laid out over what is there yet (small, clipped, the
	// rest left showing): looked at again once the printing stops.
	if (printing && !s.forced)
	{
		wait_at = boxes[best].text;
		return SCAN_WAIT;
	}
	// A glyph the font read missed (〓): the screen is read as before, never worse.
	if (text.find("\xE3\x80\x93") != std::string::npos)
		return SCAN_SCREEN;
	// The reader hasn't moved since its page went up, and other text changed elsewhere
	// (a counter, a menu another routine draws): not the script's.
	if (!s.forced && s.scan_pos == g_scan_used_pos && !boxes[best].text.Intersects(g_scan_used_rect))
		return SCAN_SCREEN;
	// Read past its end, the page may be gone (the player went on): only a box it fits is it.
	if (after && best != shaped)
		return SCAN_SCREEN;
	// A long page with no line breaks (text read whole, laid out by the box) is only the
	// box it fits: of several drawn at once (a list beside it), the largest may not be it.
	{
		const std::vector<uint32> &codes = g_scan.pages[index].codes;
		const bool broken = std::find(codes.begin(), codes.end(), S9xTr::kScanLine) != codes.end();
		if (!broken && codes.size() >= 16 && best != shaped)
			return SCAN_SCREEN;
	}
	Block b;
	b.new_page = s.scan_pos != g_scan_used_pos;
	g_scan_used_pos = s.scan_pos;
	g_scan_used_rect = boxes[best].text;
	b.rect = boxes[best].text;
	b.line_h = boxes[best].line_h;
	b.box = best;
	b.source = text;
	b.scan_values = values;
	b.from_scan = true;
	b.scan_page = (int)index;
	auto t = g_cache.text.find("s|" + text);
	if (t != g_cache.text.end() && !t->second.empty())
	{
		b.translation = t->second;
		b.done = true;
	}
	blocks.push_back(std::move(b));
	return SCAN_PAGE;
}

void Process(S9xTr::Snapshot &s, const WorkerConfig &wc, uint32 gen, bool newest)
{
	const ULONGLONG t_start = GetTickCount64();
	S9xTr::LayoutOptions opt;
	opt.min_px = wc.cfg.MinTextPx > 0 ? wc.cfg.MinTextPx : wc.target.min_px;
	opt.rtl = wc.target.rtl;
	const std::wstring font = wc.cfg.Font[0] ? std::wstring(wc.cfg.Font) : std::wstring(wc.target.font);
	const S9xTr::Rasterizer raster = [&font](const std::string &t, int px, int max_w, int dx, int dy, bool rtl, int pitch,
	                                         S9xTr::TextMask &m) {
		return Rasterize(t, px, max_w, dx, dy, rtl, pitch, font, m);
	};

	std::vector<S9xTr::Replacement> results;
	std::vector<S9xTr::Rect> covered;
	ReportData report;

	// The boxes the pixels show: where text may be, and how to put a
	// translation back (fill, lines, cursors). A box's text is one block.
	std::vector<S9xTr::TextBox> boxes = S9xTr::FindTextBoxes(s);
	std::string page_source;
	const int shaped = ScanShape(s, boxes, page_source);   // before the pixel cache lays anything out in it
	auto box_of = [&](const S9xTr::Rect &r) -> int {
		for (size_t i = 0; i < boxes.size(); i++)
		{
			const S9xTr::Rect in = boxes[i].box.Intersect(r);
			if (in.w * in.h * 2 >= r.w * r.h || boxes[i].text.Intersects(r))
				return (int)i;
		}
		return -1;
	};
	auto box_ptr = [&](int i) { return i >= 0 ? &boxes[i] : (const S9xTr::TextBox *)NULL; };

	// Blocks seen before, recognised by their pixels: no reading, no model.
	{
		std::unordered_map<std::string, uint64> hashes;
		for (const PixelEntry &e : g_cache.pixels)
		{
			if (e.fw != s.geo.frame_w || e.fh != s.geo.frame_h || e.translation.empty())
				continue;
			const S9xTr::Rect r = e.r.Intersect(s.geo.crop);
			if (r.w != e.r.w || r.h != e.r.h)
				continue;
			// Read before a mark there was seen blinking, it took the mark for text: read afresh.
			if (std::any_of(s.blinks.begin(), s.blinks.end(), [&](const S9xTr::Rect &b) { return b.Intersects(r); }))
				continue;
			// In the box of the page Scan Game knows, only that page: not a screen read of it.
			if (shaped >= 0 && !page_source.empty() && r.Intersects(boxes[shaped].text) && e.source != page_source)
				continue;
			const std::string rk = std::to_string(r.x) + "," + std::to_string(r.y) + "," + std::to_string(r.w) + "," + std::to_string(r.h);
			auto it = hashes.find(rk);
			const uint64 h = it != hashes.end() ? it->second : (hashes[rk] = S9xTr::HashPixels(s.Ptr(r.x, r.y), s.geo.crop.w, r.w, r.h));
			if (h != e.hash)
				continue;
			bool overlaps = false;
			for (const S9xTr::Rect &c : covered)
				overlaps |= c.Intersects(r);
			S9xTr::Replacement rep;
			if (!overlaps && S9xTr::BuildReplacement(s, r, e.line_h, e.translation, opt, raster, rep, box_ptr(box_of(r))))
			{
				rep.source = e.source;
				covered.push_back(rep.probe);
				results.push_back(std::move(rep));
			}
		}
	}

	std::vector<Block> blocks;
	std::wstring err;
	double read_ms = 0, model_ms = 0;
	bool ok = true;
	// Scan Game knows the page the game is printing: nothing to read. Its text
	// translated before comes from the cache; else it is translated now.
	S9xTr::Rect wait_at;
	const int scan = ScanBlock(s, boxes, shaped, blocks, wait_at);
	if (scan == SCAN_WAIT)
	{
		// Nothing read: the overlay looks again when the game stops printing.
		S9xTr::Replacement again;
		again.geo = s.geo;
		again.probe = wait_at;
		again.serial = s.serial;
		again.again = true;
		results.push_back(std::move(again));
		if (gen == g_generation.load())
			S9xTr::TheOverlay().AddResults(std::move(results));
		PostNotify(TRN_RESULTS, gen);
		return;
	}
	const bool from_scan = scan == SCAN_PAGE;
	if (from_scan && !blocks[0].done)
	{
		if (wc.cfg.PauseWhileTranslating && newest)
			PostNotify(TRN_PAUSE, gen);
		PostStatus(ST_TRANSLATING);
		const Plan plan = MakePlan(wc.cfg);
		std::vector<Block *> todo(1, &blocks[0]);
		const ULONGLONG t0 = GetTickCount64();
		const std::deque<std::pair<std::string, std::string>> shown = g_context;
		ScriptContext((size_t)blocks[0].scan_page);   // the story before it, not the last lines shown
		ok = plan.packs ? TranslateWithPacks(wc, todo, err) : TranslateTexts(plan.split ? g_server2 : g_server, wc, todo, err);
		g_context = shown;
		model_ms = (double)(GetTickCount64() - t0);
		if (ok && blocks[0].done && !blocks[0].translation.empty() && !SameText(blocks[0].translation, blocks[0].source))
			g_cache.AddText("s|" + blocks[0].source, blocks[0].translation);
		else if (!ok && !err.empty())
		{
			PostStatus(ST_ERROR, err);
			report.error = err;
		}
	}
	const bool needs_ocr = wc.cfg.Reader != TR_READER_VISION_SCREEN;
	if (needs_ocr && !from_scan)
	{
		ok = ReadWithOcr(s, wc, blocks, read_ms);
		// All the lines in one box are one passage, translated and put back whole.
		std::vector<Block> merged;
		for (Block &b : blocks)
		{
			b.box = box_of(b.rect);
			Block *into = NULL;
			for (Block &m : merged)
				if (b.box >= 0 && m.box == b.box)
					into = &m;
			if (!into)
			{
				merged.push_back(b);
				continue;
			}
			const bool below = b.rect.y >= into->rect.y;
			into->source = below ? into->source + "\n" + b.source : b.source + "\n" + into->source;
			into->ocr_text = below ? into->ocr_text + "\n" + b.ocr_text : b.ocr_text + "\n" + into->ocr_text;
			into->rect = into->rect.Union(b.rect);
		}
		for (Block &m : merged)
			if (m.box >= 0)
			{
				m.rect = boxes[m.box].text;
				m.line_h = boxes[m.box].line_h;
			}
		// A menu: each OCR line goes to the item it sits on.
		const bool cjk = SourceIsCjk(wc);
		for (Block &m : merged)
		{
			if (m.box < 0 || !boxes[m.box].list)
				continue;
			const std::vector<S9xTr::Rect> &rows = boxes[m.box].lines;
			std::vector<std::string> items(rows.size());
			for (const Block &b : blocks)
			{
				if (b.box != m.box)
					continue;
				for (size_t k = 0; k < b.line_rects.size(); k++)
				{
					int best = -1, best_overlap = 0;
					for (size_t i = 0; i < rows.size(); i++)
					{
						const int o = std::min(b.line_rects[k].Bottom(), rows[i].Bottom()) - std::max(b.line_rects[k].y, rows[i].y);
						if (o > best_overlap)
						{
							best_overlap = o;
							best = (int)i;
						}
					}
					if (best >= 0)
						items[best] = TidyOcrText(items[best] + " " + b.line_texts[k], cjk);
				}
			}
			if (std::any_of(items.begin(), items.end(), [](const std::string &t) { return t.empty(); }))
				continue;   // OCR missed an item: as one passage
			m.list = true;
			m.source = m.ocr_text = JoinLines(items);
		}
		blocks.swap(merged);
		// The vision model reads what the pixels show as text even where OCR
		// saw none (Windows OCR doesn't read columns).
		if (wc.cfg.Reader == TR_READER_VISION_BOXES)
			for (size_t i = 0; i < boxes.size(); i++)
			{
				if (std::any_of(blocks.begin(), blocks.end(), [&](const Block &b) { return b.box == (int)i; }))
					continue;
				Block b;
				b.rect = boxes[i].text;
				b.line_h = boxes[i].line_h;
				b.box = (int)i;
				b.list = boxes[i].list;
				blocks.push_back(b);
			}
		if (wc.cfg.Reader == TR_READER_OCR)
		{
			// Windows OCR reads rows only: columns need a vision model.
			const size_t before = blocks.size();
			blocks.erase(std::remove_if(blocks.begin(), blocks.end(), [&](const Block &b) {
				return b.box >= 0 && boxes[b.box].vertical;
			}), blocks.end());
			static std::string warned_game;
			if (blocks.size() != before && warned_game != wc.game_key)
			{
				warned_game = wc.game_key;
				PostStatus(ST_VERTICAL_NEEDS_VISION);
			}
		}
	}
	else if (!from_scan)
	{
		// Each box is a place the vision model is shown (ReadScreen).
		for (size_t i = 0; i < boxes.size(); i++)
		{
			Block b;
			b.rect = boxes[i].text;
			b.line_h = boxes[i].line_h;
			b.box = (int)i;
			b.list = boxes[i].list;
			blocks.push_back(b);
		}
	}

	auto wanted = [&](const Block &b) {
		for (const S9xTr::Rect &c : covered)
			if (c.Intersects(b.rect))
				return false;
		// Still being written (or something passing over it): read once it stops.
		for (const S9xTr::Rect &c : s.busy)
			if (!s.forced && c.Intersects(b.rect))
				return false;
		// The reader's new page: drawn whether or not it changed since the last look.
		return s.forced || b.new_page || s.dirty.Empty() || s.dirty.Intersects(b.rect);
	};
	blocks.erase(std::remove_if(blocks.begin(), blocks.end(), [&](const Block &b) { return !wanted(b); }), blocks.end());

	// Text seen before, wherever it is now.
	for (Block &b : blocks)
	{
		if (b.from_scan)
			continue;
		if (b.ocr_text.empty())
		{
			// A box the model found no text in, the same pixels again.
			const uint64 h = S9xTr::HashPixels(s.Ptr(b.rect.x, b.rect.y), s.geo.crop.w, b.rect.w, b.rect.h);
			if (!s.forced && NothingHere(h))   // "translate now" always looks again
				b.done = true;
			continue;
		}
		const std::string key = wc.cfg.Reader == TR_READER_VISION_BOXES ? "v|" + b.ocr_text : b.ocr_text;
		auto it = g_cache.text.find(key);
		if (it != g_cache.text.end() && !(it->second.empty() && MustChange(wc, b.ocr_text)))
		{
			b.translation = it->second;
			b.done = true;
		}
	}

	// Boxes of glyphs read before read themselves: no model for them.
	if (wc.cfg.Reader != TR_READER_OCR)
		for (Block &b : blocks)
		{
			if (b.done || b.from_scan || b.box < 0 || boxes[b.box].lines.empty())
				continue;
			std::vector<std::string> texts;
			for (const S9xTr::Rect &row : boxes[b.box].lines)
			{
				std::string t;
				if (!g_glyphs.Read(s, boxes[b.box], row, t))
					break;
				texts.push_back(t);
			}
			if (texts.size() != boxes[b.box].lines.size())
				continue;
			report.font_lines += (int)texts.size();
			b.source = JoinLines(texts);
			b.from_glyphs = true;
			auto it = g_cache.text.find("r|" + b.source);
			if (it != g_cache.text.end() && !(it->second.empty() && MustChange(wc, b.source)))
			{
				b.translation = it->second;
				b.done = true;
			}
		}

	const Plan plan = MakePlan(wc.cfg);
	Server &text_server = plan.split ? g_server2 : g_server;
	// A changed area no box explains is searched whole by the vision model.
	std::vector<S9xTr::Rect> search;
	if (wc.cfg.Reader == TR_READER_VISION_SCREEN && !from_scan)
	{
		const S9xTr::Rect &crop = s.geo.crop;
		const int dx = s.geo.dx, dy = s.geo.dy;
		const S9xTr::Rect changed = s.forced || s.dirty.Empty()
			? crop
			: S9xTr::Rect{ s.dirty.x - 8 * dx, s.dirty.y - 8 * dy, s.dirty.w + 16 * dx, s.dirty.h + 16 * dy }.Intersect(crop);
		const bool boxed = std::any_of(boxes.begin(), boxes.end(), [&](const S9xTr::TextBox &t) { return t.box.Intersects(changed); });
		if (!boxed && (covered.empty() || s.forced))
			search.push_back(changed);
	}
	// A Scan Game page was translated above, or failed to be: no reading for it.
	const bool need_model = !search.empty() || std::any_of(blocks.begin(), blocks.end(), [](const Block &b) { return !b.done && !b.from_scan; });
	if (ok && need_model)
	{
		if (wc.cfg.PauseWhileTranslating && newest)   // not for text already gone
			PostNotify(TRN_PAUSE, gen);
		PostStatus(ST_TRANSLATING);
		const ULONGLONG t0 = GetTickCount64();
		if (wc.cfg.Reader == TR_READER_OCR)
		{
			std::vector<Block *> todo;
			for (Block &b : blocks)
				if (!b.done && !b.from_scan)
					todo.push_back(&b);
			ok = plan.packs ? TranslateWithPacks(wc, todo, err) : TranslateTexts(g_server, wc, todo, err);
		}
		else if (wc.cfg.Reader == TR_READER_VISION_SCREEN)
			ok = ReadScreen(s, wc, boxes, blocks, search, covered, report, err);
		else
		{
			// The vision model copies the text out line by line (it can't
			// skip a line it is never shown whole); translating is text work.
			for (Block &b : blocks)
			{
				if (b.done || b.from_glyphs || b.from_scan)
					continue;
				if (b.box >= 0 && !boxes[b.box].lines.empty())
				{
					std::vector<std::string> texts;
					bool unread = false;   // a line the model answered out of form
					for (const S9xTr::Rect &row : boxes[b.box].lines)
					{
						std::string t;
						if (g_glyphs.Read(s, boxes[b.box], row, t))
							report.font_lines++;
						else
						{
							Block one;
							one.rect = row;
							one.vertical = boxes[b.box].vertical;
							if (!ReadBlockWithVision(s, wc, one, true, err))
							{
								if (err != kBadForm)
								{
									ok = false;   // the server itself failed
									break;
								}
								err.clear();
								unread = true;
								continue;
							}
							t = one.source;
							std::replace(t.begin(), t.end(), '\n', ' ');
							g_glyphs.Learn(s, boxes[b.box], row, t);
						}
						texts.push_back(t);
					}
					if (!ok)
						break;
					// One line the model couldn't read: the box goes as Windows OCR read it.
					if (unread && !b.ocr_text.empty())
					{
						b.source = b.ocr_text;
						b.list = false;
						b.translation.clear();
						b.done = false;
						continue;
					}
					const bool any = std::any_of(texts.begin(), texts.end(), [](const std::string &t) { return !t.empty(); });
					const bool every = std::all_of(texts.begin(), texts.end(), [](const std::string &t) { return !t.empty(); });
					if (b.list && !every)
						b.list = false;   // a choice came back empty: one passage
					std::vector<std::string> kept;
					for (const std::string &t : texts)
						if (!t.empty())
							kept.push_back(t);
					b.source = any ? JoinLines(kept) : std::string();
					b.translation.clear();
					b.done = false;
				}
				else if (!ReadBlockWithVision(s, wc, b, true, err))
				{
					if (err != kBadForm || b.ocr_text.empty())
					{
						ok = false;
						break;
					}
					err.clear();
					b.source = b.ocr_text;   // as Windows OCR read it
				}
				if (b.ocr_text.empty() && b.source.empty())
					g_nothing_here[S9xTr::HashPixels(s.Ptr(b.rect.x, b.rect.y), s.geo.crop.w, b.rect.w, b.rect.h)]++;
			}
		}

		// What the vision model read is translated as text: by the
		// translating model, or the reading model itself when it is the one,
		// unless this text was translated before.
		if (ok && wc.cfg.Reader != TR_READER_OCR)
		{
			std::vector<Block *> todo;
			for (Block &b : blocks)
			{
				if (b.done || b.from_scan || b.source.empty())
					continue;
				auto it = g_cache.text.find("r|" + b.source);
				if (it != g_cache.text.end() && !(it->second.empty() && MustChange(wc, b.source)))
				{
					b.translation = it->second;
					b.done = true;
				}
				else
					todo.push_back(&b);
			}
			ok = plan.packs ? TranslateWithPacks(wc, todo, err) : TranslateTexts(text_server, wc, todo, err);
		}
		model_ms = (double)(GetTickCount64() - t0);
		if (!ok && !err.empty())
		{
			PostStatus(ST_ERROR, err);
			report.error = err;
		}
	}

	for (Block &b : blocks)
	{
		if (b.from_scan)
		{
			b.source = FillValues(b.source, b.scan_values);
			b.translation = FillValues(b.translation, b.scan_values);
		}
		if (!b.done)
		{
			if (!b.source.empty())
				report.lines.push_back({ b.source, std::string(), false, true });
			continue;
		}
		const bool unchanged = b.translation.empty() || SameText(b.translation, b.source);
		if (unchanged && MustChange(wc, b.source.empty() ? b.ocr_text : b.source))
		{
			report.lines.push_back({ b.source.empty() ? b.ocr_text : b.source, std::string(), false, true });
			continue;   // not kept: asked again next time
		}
		if (!b.ocr_text.empty())
			g_cache.AddText(wc.cfg.Reader == TR_READER_VISION_BOXES ? "v|" + b.ocr_text : b.ocr_text,
			                unchanged ? std::string() : b.translation);
		if (wc.cfg.Reader != TR_READER_OCR && !b.source.empty() && !b.from_scan)
			g_cache.AddText("r|" + b.source, unchanged ? std::string() : b.translation);
		report.lines.push_back({ b.source, b.translation, unchanged });
		if (unchanged)
			continue;
		S9xTr::Replacement rep;
		if (!S9xTr::BuildReplacement(s, b.rect, b.line_h, b.translation, opt, raster, rep, box_ptr(b.box)))
			continue;
		rep.source = b.source;
		PixelEntry e;
		e.fw = s.geo.frame_w;
		e.fh = s.geo.frame_h;
		e.r = rep.probe;
		e.hash = rep.probe_hash;
		e.line_h = b.line_h;
		e.translation = b.translation;
		e.source = b.source;
		g_cache.AddPixel(e);
		g_context.push_back({ b.source, b.translation });
		while (g_context.size() > 8)
			g_context.pop_front();
		results.push_back(std::move(rep));
	}

	if (gen == g_generation.load())
		S9xTr::TheOverlay().AddResults(std::move(results));

	report.read_ms = read_ms;
	report.model_ms = model_ms;
	report.total_ms = (double)(GetTickCount64() - t_start);
	if (s.forced)
		SetReport(std::move(report));
	PostNotify(TRN_RESULTS, gen);
}

void WorkerMain()
{
	while (!g_quit)
	{
		WorkerConfig wc;
		S9xTr::Snapshot job;
		bool have_job = false, wipe = false, newest = true;
		uint32 gen;
		{
			std::unique_lock<std::mutex> lock(g_lock);
			g_cv.wait(lock, [] {
				return g_quit.load() || !g_jobs.empty() || g_wake_server || g_wipe_cache || g_scan_found ||
				       (g_scan_more.load() && g_want_server.load());
			});
			if (g_quit)
				break;
			wc = g_wcfg;
			gen = g_generation.load();
			g_wake_server = false;
			wipe = g_wipe_cache;
			g_wipe_cache = false;
			if (!g_jobs.empty())
			{
				job = std::move(g_jobs.back().snap);
				const uint32 job_gen = g_jobs.back().gen;
				// Newer than all read so far: the text on screen now.
				static uint64 last_seq = 0;
				newest = g_jobs.back().seq > last_seq;
				last_seq = std::max(last_seq, g_jobs.back().seq);
				g_jobs.pop_back();
				// A picture from before a game or language change is the old one's.
				have_job = job_gen == gen;
				gen = job_gen;
				g_busy = true;
			}
		}

		static std::string last_game;
		if (wc.game_key != last_game)
		{
			last_game = wc.game_key;
			g_context.clear();
			g_nothing_here.clear();
		}
		g_cache.Load(wc.game_key, wc.target.code);
		g_glyphs.Load(wc.game_key);
		if (wipe)
		{
			g_cache.Wipe();
			g_glyphs.Wipe();
			g_nothing_here.clear();
			// Scan Game's text map and script go too (and older builds' files); a scan
			// under way stops, the game goes on.
			const std::wstring cache = TranslateDir() + L"\\cache\\" + FromUtf8(wc.game_key);
			DeleteFileW(TmapPath(wc.game_key).c_str());
			DeleteFileW((cache + L"_script.txt").c_str());
			DeleteFileW((cache + L".scan").c_str());
			DeleteFileW((cache + L".scanvram").c_str());
			{
				std::lock_guard<std::mutex> lock(g_lock);
				g_scan_found = false;
			}
			g_scan = ScanState();
			g_scan.game = wc.game_key;
			g_scan_more = false;
			S9xTr::TheScanner().Learn(false);
			S9xTr::TheScanner().Track(NULL);
			SetScanStatus(std::wstring(), false);
			PostNotify(TRN_SCAN_DONE);
		}
		ScanLoad(wc);
		if (g_scan.step == ScanState::FONT || (g_scan.step == ScanState::READY && g_scan.ahead < g_scan.pages.size()))
			g_scan_more = true;
		// Translation back on: follow the game's reader again.
		if (g_scan.step == ScanState::READY && g_want_server && !S9xTr::TheScanner().Tracking() &&
		    S9xTr::TheScanner().Phase() == S9xTr::Scanner::IDLE)
			S9xTr::TheScanner().Track(&g_scan.rules);

		if (!g_want_server)
		{
			g_server.Stop();
			g_server2.Stop();
		}
		else if (EnsureServer(wc))
		{
			if (have_job)
				Process(job, wc, gen, newest);
			else
				g_scan_more = ScanStep(wc);   // between screens, the rest of the script
		}
		g_busy = false;
	}
	g_server.Stop();
	g_server2.Stop();
}

void StartWorker()
{
	if (g_thread)
		return;
	g_quit = false;
	g_thread = new std::thread(WorkerMain);
}

bool PausedNow()
{
	return Settings.Paused || Settings.ForcedPause || Settings.StopEmulation;
}

void ApplyOverlaySettings()
{
	S9xTr::Overlay &o = S9xTr::TheOverlay();
	o.SetAuto(TranslateCfg.Trigger == TR_TRIGGER_AUTO);
	o.SetMinInterval(std::max(1, TranslateCfg.ScanIntervalMs * 60 / 1000));
}

// "Starting" and "translating" stay up while that work lasts, not the usual
// few seconds; whatever comes next replaces them.
static std::string g_busy_osd;

static void EndBusyStatus()
{
	if (!g_busy_osd.empty() && GFX.InfoString == g_busy_osd)
	{
		GFX.InfoString.clear();
		GFX.InfoStringTimeout = 0;
		if (PausedNow())
			WinRefreshDisplay();
	}
	g_busy_osd.clear();
}

void ClearOverlay()
{
	EndBusyStatus();
	{
		std::lock_guard<std::mutex> lock(g_lock);
		g_jobs.clear();
	}
	g_generation++;
	g_server.Abort();
	g_server2.Abort();
	S9xTr::TheOverlay().SetPeek(false);   // after off, a new game or new settings: translations show again
	S9xTr::TheOverlay().Clear();
	if (PausedNow())
		WinRefreshDisplay();
}

void UpdateMenu()
{
	if (GUI.hMenu)
		CheckMenuItem(GUI.hMenu, ID_VIDEO_TRANSLATE_ENABLE, MF_BYCOMMAND | (TranslateCfg.Enabled ? MF_CHECKED : MF_UNCHECKED));
}

void ShowStatus(const Status &st)
{
	std::wstring text;
	switch (st.id)
	{
	case ST_STARTING: text = _L(TEXT("Translate: starting llama.cpp...")); break;
	case ST_READY: text = _L(TEXT("Translate: ready")); break;
	case ST_TRANSLATING:
	{
		// Which models are at work: the one reading the screen, the one translating.
		const Plan plan = MakePlan(TranslateCfg);
		const ModelInfo *tr = plan.split ? plan.translator : plan.reader;
		if ((plan.vision && !plan.reader) || (!plan.packs && !tr))
		{
			text = _L(TEXT("Translate: translating..."));
			break;
		}
		TCHAR buf[256];
		_sntprintf(buf, ARRAYSIZE(buf) - 1, _L(TEXT("Capturing using %s and translating using %s...")),
		           plan.vision ? plan.reader->name : _L(TEXT("Windows OCR")), plan.packs ? _L(TEXT("translation packs")) : tr->name);
		buf[ARRAYSIZE(buf) - 1] = 0;
		text = buf;
		break;
	}
	case ST_NEED_DOWNLOAD: text = _L(TEXT("Translate: download llama.cpp and a model in Video > Translate > Settings")); break;
	case ST_NEED_64BIT: text = _L(TEXT("Translate: llama.cpp needs 64-bit Windows")); break;
	case ST_NO_OCR: text = _L(TEXT("Translate: Windows OCR for the game's language is not installed (see Settings)")); break;
	case ST_VERTICAL_NEEDS_VISION: text = _L(TEXT("Translate: vertical text needs a vision model (Settings > Read with)")); break;
	case ST_SCAN: text = st.detail; break;
	default: text = std::wstring(_L(TEXT("Translate:"))) + L" " + st.detail; break;
	}
	const std::string utf8 = ToUtf8(text);
	S9xSetInfoString(utf8.c_str());
	// Scan Game pauses the game: no frame would come to show its progress.
	if (st.id == ST_SCAN && PausedNow())
		WinRefreshDisplay();
	g_busy_osd.clear();
	if ((st.id == ST_STARTING || st.id == ST_TRANSLATING) && GFX.InfoString == utf8)
	{
		g_busy_osd = utf8;
		GFX.InfoStringTimeout = 0xFFFFFFFF;
	}
}

bool ReadyToRun()
{
	const RuntimeInfo *rt = FindRuntime(TranslateCfg.Runtime);
	const Plan plan = MakePlan(TranslateCfg);
	if (plan.packs && !PacksReady(TranslateCfg))
		return false;
	if (plan.packs && !plan.reader)
		return true;   // Windows OCR and packs: no llama.cpp
	if (!DetectHardware().os64 || !rt || !RuntimeInstalled(*rt) || !plan.reader)
		return false;
	if (!(plan.vision ? ModelInstalled(*plan.reader) : ModelFileInstalled(*plan.reader)))
		return false;
	return !plan.split || ModelFileInstalled(*plan.translator);
}
}

void WinTranslateInit()
{
	S9xTr::Overlay &o = S9xTr::TheOverlay();
	o.ready = [] { return true; };
	// Scan Game watches the game read its text every frame; the snapshot
	// carries where in the script it is.
	o.frame_end = [] {
		S9xTr::Scanner &sc = S9xTr::TheScanner();
		sc.EndFrame();
		// The reader read: what the screen does next is its page being drawn (a jump: a new one).
		static int64 last_pos = -1;
		const int64 pos = sc.Position();
		if (pos != last_pos && pos >= 0)
			S9xTr::TheOverlay().MarkRead(last_pos < 0 || pos < last_pos || pos > last_pos + 64);
		last_pos = pos;
		static int last_phase = S9xTr::Scanner::IDLE;
		const int phase = sc.Phase();
		if (phase != last_phase && phase == S9xTr::Scanner::CHECKING)
			PostStatus(ST_SCAN, _L(TEXT("Scan Game: text seen; learning how the game prints it. Keep turning pages.")));
		last_phase = phase;
		S9xTr::ScanRules rules;
		std::vector<uint8> rom;
		if (sc.TakeRules(rules, rom))
		{
			// Learned while playing: the game waits while its text is read.
			S9xSetPause(PAUSE_SCAN);
			std::string title;
			const std::string game = CurrentGameKey(title);
			std::lock_guard<std::mutex> lock(g_lock);
			g_scan_rules = std::move(rules);
			g_scan_rom = std::move(rom);
			g_scan_game = game;
			g_scan_found = true;
			g_cv.notify_all();
		}
	};
	o.submit = [](S9xTr::Snapshot &s) {
		s.scan_pos = S9xTr::TheScanner().Position();
		s.scan_idle = S9xTr::TheScanner().IdleFrames();
		s.scan_values = S9xTr::TheScanner().Values();
		s.scan_drawn = S9xTr::TheOverlay().Drawn();
		std::lock_guard<std::mutex> lock(g_lock);
		g_jobs.push_back({ std::move(s), g_generation.load(), ++g_job_seq });
		while (g_jobs.size() > kMaxJobs)
			g_jobs.pop_front();   // the oldest goes
		g_cv.notify_all();
		return true;
	};
	ApplyOverlaySettings();
	if (TranslateCfg.Enabled)
	{
		// Quietly off at start-up when its files are gone.
		TranslateCfg.Enabled = false;
		if (ReadyToRun())
			WinTranslateSetEnabled(true);
	}
	UpdateMenu();
}

void WinTranslateShutdown()
{
	S9xTr::Install(false);
	S9xTr::TheScanner().Stop();
	g_want_server = false;
	g_quit = true;
	g_server.Abort();
	g_server2.Abort();
	{
		std::lock_guard<std::mutex> lock(g_lock);
		g_cv.notify_all();
	}
	if (g_thread)
	{
		g_thread->join();
		delete g_thread;
		g_thread = NULL;
	}
}

void WinTranslateSetEnabled(bool on)
{
	if (on)
	{
		if (!ReadyToRun())
		{
			S9xSetInfoString(ToUtf8(MakePlan(TranslateCfg).packs && !MakePlan(TranslateCfg).reader
			                            ? _L(TEXT("Translate: download a translation pack first"))
			                            : _L(TEXT("Translate: download llama.cpp and a model first"))).c_str());
			WinShowTranslateDialog(GUI.hWnd);
			TranslateCfg.Enabled = false;
			UpdateMenu();
			return;
		}
		TranslateCfg.Enabled = true;
		ApplyOverlaySettings();
		S9xTr::Install(true);
		StartWorker();
		g_want_server = true;
		PushConfig(true);
	}
	else
	{
		TranslateCfg.Enabled = false;
		S9xTr::Install(false);
		S9xTr::TheScanner().Stop();
		g_want_server = false;
		ClearOverlay();
		S9xClearPause(PAUSE_TRANSLATE | PAUSE_SCAN);
		g_scan_busy = false;
		PushConfig(true);
		PackUnload();
	}
	UpdateMenu();
}

bool WinTranslateEnabled()
{
	return TranslateCfg.Enabled;
}

void WinTranslateNow()
{
	if (!TranslateCfg.Enabled)
		return;
	S9xTr::Overlay &o = S9xTr::TheOverlay();
	if (PausedNow() && !Settings.StopEmulation)
	{
		o.ScanPaused();
		WinRefreshDisplay();
	}
	else
		o.RequestScan();
}

void WinTranslatePeek(bool on)
{
	S9xTr::Overlay &o = S9xTr::TheOverlay();
	if (o.Peeking() == on)
		return;
	o.SetPeek(on);
	if (TranslateCfg.Enabled && PausedNow())
	{
		o.Recomposite();
		WinRefreshDisplay();
	}
}

bool WinTranslatePeeking()
{
	return S9xTr::TheOverlay().Peeking();
}

void WinTranslateContentChanged()
{
	ClearOverlay();
	PushConfig(false);
}

void WinTranslateLanguageChanged()
{
	ClearOverlay();
	PushConfig(false);
}

void WinTranslateSettingsChanged()
{
	ApplyOverlaySettings();
	ClearOverlay();
	if (!MakePlan(TranslateCfg).packs)
		PackUnload();   // ~350 MB each, not needed now
	PushConfig(true);
}

void WinTranslateOnNotify(WPARAM what, LPARAM arg)
{
	switch (what)
	{
	case TRN_RESULTS:
		EndBusyStatus();
		if (TranslateCfg.Enabled && PausedNow())
		{
			S9xTr::TheOverlay().Recomposite();
			WinRefreshDisplay();
		}
		S9xClearPause(PAUSE_TRANSLATE);
		break;
	case TRN_PAUSE:
		// Never stop a fast-forward or rewind for a scan that began before it.
		if (TranslateCfg.Enabled && TranslateCfg.PauseWhileTranslating && (uint32)arg == g_generation.load() &&
		    !Settings.TurboMode && !Settings.Rewinding)
			S9xSetPause(PAUSE_TRANSLATE);
		break;
	case TRN_STATUS:
	{
		std::deque<Status> list;
		{
			std::lock_guard<std::mutex> lock(g_lock);
			list.swap(g_status);
		}
		if (!list.empty())
			ShowStatus(list.back());
		break;
	}
	case TRN_DISABLE:
		if (TranslateCfg.Enabled)
			WinTranslateSetEnabled(false);
		break;
	case TRN_SCAN_DONE:
		S9xClearPause(PAUSE_SCAN);
		g_scan_busy = false;
		g_scan_progress = -1;
		break;
	}
}

namespace WinTr
{
// Packs that translate the game's language (any of the usual ones when it is
// found out by itself) into File > Language's.
bool PacksReady(const WinTranslateConfig &cfg)
{
	if (!OrtInstalled())
		return false;
	const std::string to = PackLang(TargetLanguage().code);
	const std::vector<std::string> from = cfg.Source[0] ? std::vector<std::string>(1, PackLang(cfg.Source))
	                                                     : std::vector<std::string>{ "ja", "zh", "ko", "en" };
	for (const std::string &f : from)
	{
		const std::vector<const PackInfo *> route = PackRoute(f, to);
		if (!route.empty() && std::all_of(route.begin(), route.end(), [](const PackInfo *p) { return PackInstalled(*p); }))
			return true;
	}
	return false;
}

void TestNow()
{
	if (!TranslateCfg.Enabled)
		WinTranslateSetEnabled(true);
	if (!TranslateCfg.Enabled)
		return;
	WinTranslateNow();
}

uint32 ReportSerial()
{
	std::lock_guard<std::mutex> lock(g_lock);
	return g_report_serial;
}

std::wstring Report()
{
	ReportData r;
	{
		std::lock_guard<std::mutex> lock(g_lock);
		if (!g_report_serial)
			return std::wstring();
		r = g_report;
	}
	wchar_t head[200];
	swprintf(head, ARRAYSIZE(head), L"%s %.0f ms   %s %.0f ms   %s %.0f ms\r\n", _L(TEXT("Reading:")), r.read_ms,
	         _L(TEXT("Model:")), r.model_ms, _L(TEXT("Total:")), r.total_ms);
	std::wstring out = head;
	if (r.font_lines > 0)
	{
		wchar_t font[160];
		swprintf(font, ARRAYSIZE(font), _L(TEXT("%d lines read from the game's learned font, no model")), r.font_lines);
		out += std::wstring(font) + L"\r\n";
	}
	if (!r.error.empty())
		out += std::wstring(_L(TEXT("Error:"))) + L" " + r.error + L"\r\n";
	if (r.lines.empty() && r.error.empty())
		out += _L(TEXT("No new text found."));
	for (const ReportLine &l : r.lines)
		out += L"\x2022 " + FromUtf8(l.source) + L"\r\n    \x2192 " +
		       (l.missing     ? std::wstring(_L(TEXT("(read, but no translation came back)")))
		        : l.unchanged ? std::wstring(_L(TEXT("(left as it is)")))
		                      : FromUtf8(l.translation)) + L"\r\n";
	return out;
}

void ClearGameCache()
{
	if (g_scan_busy)
	{
		g_scan_cancel = true;   // the font being read stops now; the wipe follows
		g_server.Abort();
	}
	StartWorker();
	ClearOverlay();
	PushConfig(false);
	std::lock_guard<std::mutex> lock(g_lock);
	g_wipe_cache = true;
	g_cv.notify_all();
}

bool ServerBusyWith(const char *runtime, const char *model)
{
	if (!TranslateCfg.Enabled)
		return false;
	return (runtime && !strcmp(runtime, TranslateCfg.Runtime)) ||
	       (model && (!strcmp(model, TranslateCfg.Model) || !strcmp(model, TranslateCfg.Translator)));
}

// Scan Game's look at the game, unseen: from where it is, then from power-on, it
// runs flat out with Start, A and B pressed now and then until the scanner has
// learned how its text is stored. Everything then goes back as it was.
static bool LearnHidden(S9xTr::ScanRules &rules, std::vector<uint8> &rom)
{
	const bool8 shots = Settings.SnapshotScreenshots;
	Settings.SnapshotScreenshots = FALSE;
	std::vector<uint8> saved(S9xFreezeSize());
	if (saved.empty() || !S9xFreezeGameMem(saved.data(), (uint32)saved.size()))
	{
		Settings.SnapshotScreenshots = shots;
		return false;
	}
	// No sound, no SRAM written to disk, no overlay, the pads ours alone.
	void (*translate_hook)(uint16 *, int, int, int) = S9xTranslateHook;
	const auto autosave = Settings.AutoSaveDelay;
	const auto sram_modified = CPU.SRAMModified;
	const auto autosave_timer = CPU.AutoSaveTimer;
	const uint16 pad = MovieGetJoypad(0);
	S9xTranslateHook = NULL;
	S9xSetSamplesAvailableCallback(NULL, NULL);
	S9xRunAheadSaveAudio();
	Settings.AutoSaveDelay = 0;
	Settings.InRunAhead = TRUE;
	S9xPadOverride = TRUE;

	S9xTr::Scanner &sc = S9xTr::TheScanner();
	HWND dlg = WinTranslateDialog();
	HWND label = dlg ? GetDlgItem(dlg, IDC_TR_SCAN_STATUS) : NULL, line = dlg ? GetDlgItem(dlg, IDC_TR_PROGRESS_TEXT) : NULL,
	     bar = dlg ? GetDlgItem(dlg, IDC_TR_PROGRESS) : NULL;
	// It plays (textscan.cpp): from here, then from power-on, presses that bring up new
	// text are followed up, until the reader is learned.
	const bool found = S9xTr::ScanExplore(36000, [&](int percent) {
		// This thread is busy here: the dialog is drawn from it, now.
		g_scan_progress = percent * 4;
		wchar_t buf[200];
		swprintf(buf, 200, _L(TEXT("Scan Game: playing the game to find its text (%d%%)...")), percent);
		SetScanStatus(buf, false);
		for (HWND h : { label, line })
			if (h)
			{
				SetWindowTextW(h, buf);
				UpdateWindow(h);
			}
		if (bar)
		{
			SendMessage(bar, PBM_SETPOS, g_scan_progress.load(), 0);
			UpdateWindow(bar);
		}
		MSG m;
		PeekMessage(&m, NULL, 0, 0, PM_NOREMOVE);   // Windows sees we're alive; nothing is handled
		return !g_scan_cancel.load();
	}, rules, rom);
	sc.Learn(false);
	sc.EndFrame();

	S9xPadOverride = FALSE;
	Settings.InRunAhead = FALSE;
	S9xUnfreezeGameMem(saved.data(), (uint32)saved.size());
	Settings.SnapshotScreenshots = shots;
	Settings.AutoSaveDelay = autosave;
	CPU.SRAMModified = sram_modified;
	CPU.AutoSaveTimer = autosave_timer;
	MovieSetJoypad(0, pad);
	S9xRunAheadLoadAudio();
	S9xSetSamplesAvailableCallback(S9xSoundCallback, NULL);
	S9xTranslateHook = translate_hook;
	IPPU.RenderThisFrame = TRUE;
	return found;
}

// Scan Game: the game pauses, its whole text is found and read once into the
// game's text map, then it goes on; pages are translated as they come up.
void ScanGame()
{
	if (Settings.StopEmulation)
		SetScanStatus(_L(TEXT("Scan Game: load a game first.")), true);
	else if (Settings.SuperGameBoy || Settings.SGB_BIOSModeActive)
		SetScanStatus(_L(TEXT("Scan Game: Game Boy games aren't supported yet.")), true);
	else if (S9xMovieActive()
#ifdef NETPLAY_SUPPORT
	         || Settings.NetPlay
#endif
#ifdef LUA_SUPPORT
	         || S9xLuaActive
#endif
	)
		SetScanStatus(_L(TEXT("Scan Game: stop the movie, netplay or Lua script first.")), true);
	else
	{
		g_scan_busy = true;
		g_scan_cancel = false;
		g_scan_progress = 0;
		S9xSetPause(PAUSE_SCAN);
		S9xTr::ScanRules rules;
		std::vector<uint8> rom;
		if (LearnHidden(rules, rom))
		{
			std::string title;
			const std::string game = CurrentGameKey(title);
			SetScanStatus(_L(TEXT("Scan Game: found how the game stores its text; reading it...")), true);
			std::lock_guard<std::mutex> lock(g_lock);
			g_scan_rules = std::move(rules);
			g_scan_rom = std::move(rom);
			g_scan_game = game;
			g_scan_found = true;
			g_cv.notify_all();
		}
		else
		{
			// Couldn't get there on its own: it learns when the player shows it some text.
			g_scan_progress = -1;
			S9xClearPause(PAUSE_SCAN);
			S9xTr::TheScanner().Learn(true);
			SetScanStatus(_L(TEXT("Scan Game: couldn't reach any text on its own. Play until some shows; it is read then.")), true);
		}
	}
}

bool ScanBusy()
{
	return g_scan_busy.load();
}

int ScanProgress()
{
	return g_scan_progress.load();
}

// Stop: the font read so far is kept, the game goes on.
void ScanCancel()
{
	if (!g_scan_busy)
		return;
	g_scan_cancel = true;
	g_server.Abort();
	if (g_scan_progress < 0)   // waiting for the player to show some text: nothing runs
	{
		S9xTr::TheScanner().Learn(false);
		g_scan_busy = false;
		SetScanStatus(_L(TEXT("Scan stopped.")), true);
	}
}

std::wstring ScanStatus()
{
	const S9xTr::Scanner &sc = S9xTr::TheScanner();
	if (sc.Phase() == S9xTr::Scanner::FINDING)
		return _L(TEXT("Watching: play until the game shows some text."));
	if (sc.Phase() == S9xTr::Scanner::CHECKING)
	{
		wchar_t buf[200];
		swprintf(buf, 200, _L(TEXT("Learning how the game prints: %d letters so far. Keep turning pages.")), sc.Letters());
		return buf;
	}
	std::lock_guard<std::mutex> lock(g_lock);
	return g_scan_status;
}
}
