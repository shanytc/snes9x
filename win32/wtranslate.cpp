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
}

namespace
{
using namespace WinTr;

enum
{
	TRN_RESULTS = 1,
	TRN_PAUSE,
	TRN_STATUS,
	TRN_DISABLE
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
	ST_VERTICAL_NEEDS_VISION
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

	const bool cjk = FindLanguage(wc.source_code.c_str()) ? FindLanguage(wc.source_code.c_str())->cjk
	                                                      : (wcscmp(tag, L"en") != 0 && wcscmp(tag, L"ko") != 0);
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
			cur.r = cur.r.Union(wr);
			cur.text += (cur.text.empty() ? "" : " ") + ol.word_text[i];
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
		context += "Earlier lines and their translations:\n";
		for (auto &c : g_context)
			context += "- " + c.first + " => " + c.second + "\n";
		context += "\n";
	}
	// A menu's choices go one by one; their answers come back in order.
	struct Item
	{
		Block *b;
		size_t line;
		std::string text;
	};
	std::vector<Item> flat;
	for (Block *b : items)
	{
		if (b->list)
		{
			const std::vector<std::string> lines = SplitLines(b->source);
			for (size_t k = 0; k < lines.size(); k++)
				flat.push_back({ b, k, lines[k] });
		}
		else
			flat.push_back({ b, 0, b->source });
	}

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
			        (it.b->list ? ",\"choice\":true}" : "}");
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
			if ((text->s.empty() && !flat[(size_t)k].text.empty()) || (MustChange(wc, flat[(size_t)k].text) && SameText(text->s, flat[(size_t)k].text)))
				continue;   // an empty answer, or the text handed back, is no answer
			got[(size_t)k] = text->s;
			have[(size_t)k] = true;
		}
		// No ids to go by, but one answer per item: they came in order.
		if (!any_id && arr->a.size() == ids.size())
			for (size_t n = 0; n < ids.size(); n++)
			{
				const JValue *text = arr->a[n].Get("text");
				if (text && text->t == JValue::Str && (!text->s.empty() || flat[ids[n]].text.empty()) &&
				    !(MustChange(wc, flat[ids[n]].text) && SameText(text->s, flat[ids[n]].text)))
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
			if (!PackTranslate(route, threads, std::vector<std::string>(1, part), out, err))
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
	const bool needs_ocr = wc.cfg.Reader != TR_READER_VISION_SCREEN;
	if (needs_ocr)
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
		const LangInfo *src_lang = FindLanguage(wc.source_code.c_str());
		const bool cjk = src_lang ? src_lang->cjk : true;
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
	else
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
		return s.forced || s.dirty.Empty() || s.dirty.Intersects(b.rect);
	};
	blocks.erase(std::remove_if(blocks.begin(), blocks.end(), [&](const Block &b) { return !wanted(b); }), blocks.end());

	// Text seen before, wherever it is now.
	for (Block &b : blocks)
	{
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
			if (b.done || b.box < 0 || boxes[b.box].lines.empty())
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
	if (wc.cfg.Reader == TR_READER_VISION_SCREEN)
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
	const bool need_model = !search.empty() || std::any_of(blocks.begin(), blocks.end(), [](const Block &b) { return !b.done; });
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
				if (!b.done)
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
				if (b.done || b.from_glyphs)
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
				if (b.done || b.source.empty())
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
		if (wc.cfg.Reader != TR_READER_OCR && !b.source.empty())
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
			g_cv.wait(lock, [] { return g_quit.load() || !g_jobs.empty() || g_wake_server || g_wipe_cache; });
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
		}

		if (!g_want_server)
		{
			g_server.Stop();
			g_server2.Stop();
		}
		else if (EnsureServer(wc) && have_job)
			Process(job, wc, gen, newest);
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
	default: text = std::wstring(_L(TEXT("Translate:"))) + L" " + st.detail; break;
	}
	const std::string utf8 = ToUtf8(text);
	S9xSetInfoString(utf8.c_str());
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
	o.submit = [](S9xTr::Snapshot &s) {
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
		g_want_server = false;
		ClearOverlay();
		S9xClearPause(PAUSE_TRANSLATE);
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
}
