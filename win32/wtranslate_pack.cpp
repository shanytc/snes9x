// Video > Translate: translation packs. One language pair's translation model
// (Opus-MT, a Marian encoder-decoder) run in this process by ONNX Runtime,
// which is loaded from translate\bin when first needed: no llama.cpp, no GPU.

#include "wtranslate_internal.h"

#include <math.h>
#include <string.h>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace WinTr
{
namespace
{

// ONNX Runtime's C API through its function table: only the entries used, at
// their places in OrtApi (onnxruntime_c_api.h). The table only grows at its
// end between versions, so these don't move.
struct OrtStatus;
struct OrtEnv;
struct OrtSession;
struct OrtSessionOptions;
struct OrtMemoryInfo;
struct OrtValue;
struct OrtTensorTypeAndShapeInfo;
struct OrtAllocator;
struct OrtRunOptions;

#define ORT_CALL __stdcall
enum
{
	kGetErrorMessage = 2, kCreateEnv = 3, kDisableTelemetryEvents = 6, kCreateSession = 7, kRun = 9, kCreateSessionOptions = 10,
	kSetSessionGraphOptimizationLevel = 23, kSetIntraOpNumThreads = 24, kSetInterOpNumThreads = 25,
	kSessionGetInputCount = 30, kSessionGetOutputCount = 31, kSessionGetInputName = 36, kSessionGetOutputName = 37,
	kCreateTensorWithDataAsOrtValue = 49, kGetTensorMutableData = 51, kGetDimensionsCount = 61, kGetDimensions = 62,
	kGetTensorTypeAndShape = 65, kCreateCpuMemoryInfo = 69, kAllocatorFree = 76, kGetAllocatorWithDefaultOptions = 78,
	kReleaseEnv = 92, kReleaseStatus = 93, kReleaseMemoryInfo = 94, kReleaseSession = 95, kReleaseValue = 96,
	kReleaseTensorTypeAndShapeInfo = 99, kReleaseSessionOptions = 100
};
enum { kFloat = 1, kInt64 = 7, kBool = 9 };                     // ONNXTensorElementDataType
enum { kLogWarning = 2, kOptimizeAll = 99, kArenaAllocator = 1, kMemTypeDefault = 0 };

typedef const char *(ORT_CALL *GetErrorMessageFn)(const OrtStatus *);
typedef OrtStatus *(ORT_CALL *CreateEnvFn)(int, const char *, OrtEnv **);
typedef OrtStatus *(ORT_CALL *DisableTelemetryEventsFn)(const OrtEnv *);
typedef OrtStatus *(ORT_CALL *CreateSessionFn)(const OrtEnv *, const wchar_t *, const OrtSessionOptions *, OrtSession **);
typedef OrtStatus *(ORT_CALL *RunFn)(OrtSession *, const OrtRunOptions *, const char *const *, const OrtValue *const *, size_t,
                                     const char *const *, size_t, OrtValue **);
typedef OrtStatus *(ORT_CALL *CreateSessionOptionsFn)(OrtSessionOptions **);
typedef OrtStatus *(ORT_CALL *SetSessionGraphOptimizationLevelFn)(OrtSessionOptions *, int);
typedef OrtStatus *(ORT_CALL *SetIntraOpNumThreadsFn)(OrtSessionOptions *, int);
typedef OrtStatus *(ORT_CALL *SetInterOpNumThreadsFn)(OrtSessionOptions *, int);
typedef OrtStatus *(ORT_CALL *SessionGetCountFn)(const OrtSession *, size_t *);
typedef OrtStatus *(ORT_CALL *SessionGetNameFn)(const OrtSession *, size_t, OrtAllocator *, char **);
typedef OrtStatus *(ORT_CALL *CreateTensorWithDataAsOrtValueFn)(const OrtMemoryInfo *, void *, size_t, const int64_t *, size_t, int,
                                                                 OrtValue **);
typedef OrtStatus *(ORT_CALL *GetTensorMutableDataFn)(OrtValue *, void **);
typedef OrtStatus *(ORT_CALL *GetDimensionsCountFn)(const OrtTensorTypeAndShapeInfo *, size_t *);
typedef OrtStatus *(ORT_CALL *GetDimensionsFn)(const OrtTensorTypeAndShapeInfo *, int64_t *, size_t);
typedef OrtStatus *(ORT_CALL *GetTensorTypeAndShapeFn)(const OrtValue *, OrtTensorTypeAndShapeInfo **);
typedef OrtStatus *(ORT_CALL *CreateCpuMemoryInfoFn)(int, int, OrtMemoryInfo **);
typedef OrtStatus *(ORT_CALL *AllocatorFreeFn)(OrtAllocator *, void *);
typedef OrtStatus *(ORT_CALL *GetAllocatorWithDefaultOptionsFn)(OrtAllocator **);
typedef void(ORT_CALL *ReleaseFn)(void *);

struct OrtApiBase
{
	const void *const *(ORT_CALL *GetApi)(uint32 version);
	const char *(ORT_CALL *GetVersionString)(void);
};
typedef const OrtApiBase *(ORT_CALL *GetApiBaseFn)(void);

HMODULE g_dll = NULL;
const void *const *g_api = NULL;
OrtEnv *g_env = NULL;
OrtMemoryInfo *g_mem = NULL;

template <class F> F Fn(int slot)
{
	return (F)g_api[slot];
}

// False (and the message in error) when ONNX Runtime reported a failure.
bool Ok(OrtStatus *st, std::wstring &error)
{
	if (!st)
		return true;
	error = L"ONNX Runtime: " + FromUtf8(Fn<GetErrorMessageFn>(kGetErrorMessage)(st));
	Fn<ReleaseFn>(kReleaseStatus)(st);
	return false;
}

void Release(int slot, void *p)
{
	if (p)
		Fn<ReleaseFn>(slot)(p);
}

bool LoadRuntime(std::wstring &error)
{
	if (g_api)
		return true;
	const OrtRuntimeInfo *rt = OrtRuntime();
	if (!rt || !OrtInstalled())
	{
		error = L"ONNX Runtime isn't downloaded (Video > Translate > Settings)";
		return false;
	}
	// Its own folder first for anything it loads.
	g_dll = LoadLibraryExW(OrtDll().c_str(), NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
	GetApiBaseFn base = g_dll ? (GetApiBaseFn)GetProcAddress(g_dll, "OrtGetApiBase") : NULL;
	const OrtApiBase *b = base ? base() : NULL;
	g_api = b ? b->GetApi(rt->api_version) : NULL;
	if (!g_api)
	{
		error = L"could not load " + OrtDll();
		if (g_dll)
			FreeLibrary(g_dll);
		g_dll = NULL;
		return false;
	}
	if (!Ok(Fn<CreateEnvFn>(kCreateEnv)(kLogWarning, "translate", &g_env), error) ||
	    !Ok(Fn<CreateCpuMemoryInfoFn>(kCreateCpuMemoryInfo)(kArenaAllocator, kMemTypeDefault, &g_mem), error))
	{
		g_api = NULL;
		return false;
	}
	Fn<DisableTelemetryEventsFn>(kDisableTelemetryEvents)(g_env);
	return true;
}

// A tensor over memory the caller keeps alive until it is released.
struct Value
{
	OrtValue *v = NULL;
	Value() = default;
	Value(const Value &) = delete;
	Value &operator=(const Value &) = delete;
	~Value() { Release(kReleaseValue, v); }
};

bool MakeTensor(Value &out, void *data, size_t bytes, const std::vector<int64_t> &shape, int type, std::wstring &error)
{
	static float dummy = 0;
	return Ok(Fn<CreateTensorWithDataAsOrtValueFn>(kCreateTensorWithDataAsOrtValue)(g_mem, data ? data : &dummy, bytes, shape.data(),
	                                                                                 shape.size(), type, &out.v), error);
}

std::vector<int64_t> Shape(OrtValue *v)
{
	std::vector<int64_t> d;
	OrtTensorTypeAndShapeInfo *ti = NULL;
	std::wstring e;
	size_t n = 0;
	if (Ok(Fn<GetTensorTypeAndShapeFn>(kGetTensorTypeAndShape)(v, &ti), e) && Ok(Fn<GetDimensionsCountFn>(kGetDimensionsCount)(ti, &n), e))
	{
		d.resize(n);
		Ok(Fn<GetDimensionsFn>(kGetDimensions)(ti, d.data(), n), e);
	}
	Release(kReleaseTensorTypeAndShapeInfo, ti);
	return d;
}

// ---- The tokenizer: SentencePiece unigram (source.spm) + vocab.json ids ----

std::string ReadAll(const std::wstring &path)
{
	std::string s;
	FILE *f = _wfopen(path.c_str(), L"rb");
	if (!f)
		return s;
	fseek(f, 0, SEEK_END);
	const long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (n > 0)
	{
		s.resize((size_t)n);
		s.resize(fread(&s[0], 1, s.size(), f));
	}
	fclose(f);
	return s;
}

uint64 Varint(const std::string &b, size_t &i)
{
	uint64 r = 0;
	for (int s = 0; i < b.size() && s < 64; s += 7)
	{
		const uint8 c = (uint8)b[i++];
		r |= (uint64)(c & 0x7F) << s;
		if (!(c & 0x80))
			break;
	}
	return r;
}

// Each field of a protobuf message: fn(field, varint value, bytes).
template <class F> void Fields(const std::string &b, F fn)
{
	size_t i = 0;
	while (i < b.size())
	{
		const uint64 key = Varint(b, i);
		const int field = (int)(key >> 3), wire = (int)(key & 7);
		uint64 v = 0;
		size_t len = 0;
		if (wire == 0)
			v = Varint(b, i);
		else if (wire == 1)
			len = 8;
		else if (wire == 2)
			len = (size_t)Varint(b, i);
		else if (wire == 5)
			len = 4;
		else
			return;
		if (i + len > b.size())
			return;
		fn(field, v, b.substr(i, len));
		i += len;
	}
}

const std::string kSpace = "\xE2\x96\x81";   // U+2581, SentencePiece's word start

struct Tokenizer
{
	std::unordered_map<std::string, float> score;   // normal pieces
	size_t max_len = 0;
	float min_score = 0;
	std::unordered_map<std::string, int64_t> ids;
	std::vector<std::string> pieces;

	bool Load(const std::wstring &spm, const std::wstring &vocab)
	{
		const std::string b = ReadAll(spm);
		Fields(b, [&](int f, uint64, const std::string &msg) {
			if (f != 1)
				return;
			std::string piece;
			float sc = 0;
			int type = 1;
			Fields(msg, [&](int g, uint64 v, const std::string &x) {
				if (g == 1)
					piece = x;
				else if (g == 2 && x.size() == 4)
					memcpy(&sc, x.data(), 4);
				else if (g == 3)
					type = (int)v;
			});
			if (type == 1 || type == 4)   // normal, user-defined
			{
				score[piece] = sc;
				max_len = std::max(max_len, piece.size());
				min_score = std::min(min_score, sc);
			}
		});
		return !score.empty() && LoadVocab(ReadAll(vocab));
	}

	// vocab.json: {"piece": id, ...}
	bool LoadVocab(const std::string &s)
	{
		size_t i = s.find('{');
		if (i == std::string::npos)
			return false;
		i++;
		auto str = [&](std::string &out) {
			out.clear();
			i++;
			while (i < s.size() && s[i] != '"')
			{
				if (s[i] != '\\')
				{
					out += s[i++];
					continue;
				}
				const char e = i + 1 < s.size() ? s[i + 1] : 0;
				i += 2;
				if (e != 'u')
				{
					out += e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e == 'b' ? '\b' : e == 'f' ? '\f' : e;
					continue;
				}
				uint32 cp = (uint32)strtoul(s.substr(i, 4).c_str(), NULL, 16);
				i += 4;
				if (cp >= 0xD800 && cp < 0xDC00 && i + 6 <= s.size() && s[i] == '\\' && s[i + 1] == 'u')
				{
					const uint32 lo = (uint32)strtoul(s.substr(i + 2, 4).c_str(), NULL, 16);
					i += 6;
					cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
				}
				if (cp < 0x80)
					out += (char)cp;
				else if (cp < 0x800)
				{
					out += (char)(0xC0 | cp >> 6);
					out += (char)(0x80 | (cp & 63));
				}
				else if (cp < 0x10000)
				{
					out += (char)(0xE0 | cp >> 12);
					out += (char)(0x80 | (cp >> 6 & 63));
					out += (char)(0x80 | (cp & 63));
				}
				else
				{
					out += (char)(0xF0 | cp >> 18);
					out += (char)(0x80 | (cp >> 12 & 63));
					out += (char)(0x80 | (cp >> 6 & 63));
					out += (char)(0x80 | (cp & 63));
				}
			}
			i++;
		};
		std::string key;
		while (i < s.size())
		{
			while (i < s.size() && s[i] != '"' && s[i] != '}')
				i++;
			if (i >= s.size() || s[i] == '}')
				break;
			str(key);
			while (i < s.size() && s[i] != ':')
				i++;
			if (i >= s.size())
				break;
			const int64_t id = (int64_t)strtoll(s.c_str() + i + 1, NULL, 10);
			ids[key] = id;
			if (id >= 0 && id < 10000000)
			{
				if (id >= (int64_t)pieces.size())
					pieces.resize((size_t)id + 1);
				pieces[(size_t)id] = key;
			}
			while (i < s.size() && s[i] != ',' && s[i] != '}')
				i++;
		}
		return !ids.empty();
	}

	// nmt_nfkc (NFKC here), runs of spaces as one, a leading word start.
	static std::string Normalize(const std::string &text)
	{
		std::wstring w = FromUtf8(text);
		typedef int(WINAPI * NormalizeFn)(int, LPCWSTR, int, LPWSTR, int);
		static NormalizeFn normalize = (NormalizeFn)GetProcAddress(LoadLibraryW(L"normaliz.dll"), "NormalizeString");
		if (normalize && !w.empty())
		{
			const int n = normalize(5 /* NormalizationKC */, w.c_str(), (int)w.size(), NULL, 0);
			if (n > 0)
			{
				std::wstring o((size_t)n, 0);
				const int m = normalize(5, w.c_str(), (int)w.size(), &o[0], n);
				if (m > 0)
				{
					o.resize((size_t)m);
					w.swap(o);
				}
			}
		}
		std::wstring c;
		bool space = true;
		for (wchar_t ch : w)
		{
			if (ch == L' ' || ch == L'\t' || ch == L'\n' || ch == L'\r' || ch == 0x3000)
			{
				if (!space)
					c += L' ';
				space = true;
			}
			else if (ch >= 0x20)
			{
				c += ch;
				space = false;
			}
		}
		while (!c.empty() && c.back() == L' ')
			c.pop_back();
		const std::string s = ToUtf8(L" " + c);
		std::string out;
		for (char ch : s)
			if (ch == ' ')
				out += kSpace;
			else
				out += ch;
		return out;
	}

	// The best split by piece scores (Viterbi); a character no piece covers is <unk>.
	std::vector<int64_t> Encode(const std::string &text, int64_t eos) const
	{
		const std::string s = Normalize(text);
		const size_t n = s.size();
		auto boundary = [&](size_t i) { return i >= n || ((uint8)s[i] & 0xC0) != 0x80; };
		std::vector<double> best(n + 1, -1e300);
		std::vector<size_t> from(n + 1, 0);
		std::vector<char> unk(n + 1, 0);
		best[0] = 0;
		const double unk_score = min_score - 10.0;
		for (size_t i = 0; i < n; i++)
		{
			if (!boundary(i) || best[i] <= -1e299)
				continue;
			bool any = false;
			for (size_t len = 1; len <= max_len && i + len <= n; len++)
			{
				if (!boundary(i + len))
					continue;
				auto it = score.find(s.substr(i, len));
				if (it == score.end())
					continue;
				any = true;
				if (best[i] + it->second > best[i + len])
				{
					best[i + len] = best[i] + it->second;
					from[i + len] = i;
					unk[i + len] = 0;
				}
			}
			size_t j = i + 1;
			while (!boundary(j))
				j++;
			if (!any || best[j] <= -1e299)
				if (best[i] + unk_score > best[j])
				{
					best[j] = best[i] + unk_score;
					from[j] = i;
					unk[j] = 1;
				}
		}
		std::vector<int64_t> out;
		for (size_t e = n; e > 0; e = from[e])
		{
			auto it = ids.find(s.substr(from[e], e - from[e]));
			out.push_back(!unk[e] && it != ids.end() ? it->second : 1);   // 1 = <unk>
		}
		std::reverse(out.begin(), out.end());
		out.push_back(eos);
		return out;
	}

	std::string Decode(const std::vector<int64_t> &tokens) const
	{
		std::string s;
		for (int64_t id : tokens)
			if (id > 1 && id < (int64_t)pieces.size() && pieces[(size_t)id] != "<pad>")
				s += pieces[(size_t)id];
		std::string out;
		for (size_t i = 0; i < s.size();)
			if (s.compare(i, kSpace.size(), kSpace) == 0)
			{
				out += ' ';
				i += kSpace.size();
			}
			else
				out += s[i++];
		const size_t a = out.find_first_not_of(' ');
		return a == std::string::npos ? std::string() : out.substr(a);
	}
};

// ---- One pack: its two sessions and its settings ----

int64_t ConfigInt(const std::string &json, const char *key, int64_t fallback)
{
	const std::string k = std::string("\"") + key + "\"";
	const size_t at = json.find(k);
	if (at == std::string::npos)
		return fallback;
	const size_t colon = json.find(':', at + k.size());
	if (colon == std::string::npos)
		return fallback;
	char *end = NULL;
	const long long v = strtoll(json.c_str() + colon + 1, &end, 10);
	return end && end != json.c_str() + colon + 1 ? (int64_t)v : fallback;
}

struct Model
{
	OrtSession *enc = NULL, *dec = NULL;
	Tokenizer tok;
	std::vector<std::string> dec_in, dec_out;
	int64_t start = 0, eos = 0, pad = 0, heads = 8, head_dim = 64;

	~Model()
	{
		Release(kReleaseSession, enc);
		Release(kReleaseSession, dec);
	}

	static bool Names(OrtSession *s, bool inputs, std::vector<std::string> &out, std::wstring &error)
	{
		OrtAllocator *al = NULL;
		size_t n = 0;
		if (!Ok(Fn<GetAllocatorWithDefaultOptionsFn>(kGetAllocatorWithDefaultOptions)(&al), error) ||
		    !Ok(Fn<SessionGetCountFn>(inputs ? kSessionGetInputCount : kSessionGetOutputCount)(s, &n), error))
			return false;
		for (size_t i = 0; i < n; i++)
		{
			char *name = NULL;
			if (!Ok(Fn<SessionGetNameFn>(inputs ? kSessionGetInputName : kSessionGetOutputName)(s, i, al, &name), error))
				return false;
			out.push_back(name);
			Fn<AllocatorFreeFn>(kAllocatorFree)(al, name);
		}
		return true;
	}

	bool Open(const std::wstring &path, int threads, OrtSession *&s, std::wstring &error)
	{
		OrtSessionOptions *so = NULL;
		bool ok = Ok(Fn<CreateSessionOptionsFn>(kCreateSessionOptions)(&so), error) &&
		          Ok(Fn<SetIntraOpNumThreadsFn>(kSetIntraOpNumThreads)(so, threads), error) &&
		          Ok(Fn<SetInterOpNumThreadsFn>(kSetInterOpNumThreads)(so, 1), error) &&
		          Ok(Fn<SetSessionGraphOptimizationLevelFn>(kSetSessionGraphOptimizationLevel)(so, kOptimizeAll), error) &&
		          Ok(Fn<CreateSessionFn>(kCreateSession)(g_env, path.c_str(), so, &s), error);
		Release(kReleaseSessionOptions, so);
		return ok;
	}

	bool Load(const PackInfo &p, int threads, std::wstring &error)
	{
		if (!tok.Load(PackPath(p, PACK_SPM), PackPath(p, PACK_VOCAB)))
		{
			error = L"could not read the " + FromUtf8(p.id) + L" pack's vocabulary";
			return false;
		}
		const std::string cfg = ReadAll(PackPath(p, PACK_CONFIG));
		pad = ConfigInt(cfg, "pad_token_id", (int64_t)tok.pieces.size() - 1);
		start = ConfigInt(cfg, "decoder_start_token_id", pad);
		eos = ConfigInt(cfg, "eos_token_id", 0);
		heads = std::max<int64_t>(1, ConfigInt(cfg, "decoder_attention_heads", 8));
		head_dim = ConfigInt(cfg, "d_model", 512) / heads;
		return Open(PackPath(p, PACK_ENCODER), threads, enc, error) && Open(PackPath(p, PACK_DECODER), threads, dec, error) &&
		       Names(dec, true, dec_in, error) && Names(dec, false, dec_out, error) && !dec_out.empty();
	}

	// One sentence, greedy, with the decoder's past kept between steps.
	bool Translate(const std::string &text, std::string &out, std::wstring &error)
	{
		std::vector<int64_t> src = tok.Encode(text, eos);
		const int64_t n = (int64_t)src.size();
		std::vector<int64_t> mask((size_t)n, 1);
		Value src_v, mask_v, hidden;
		if (!MakeTensor(src_v, src.data(), src.size() * 8, { 1, n }, kInt64, error) ||
		    !MakeTensor(mask_v, mask.data(), mask.size() * 8, { 1, n }, kInt64, error))
			return false;
		{
			const char *in_names[] = { "input_ids", "attention_mask" };
			const OrtValue *ins[] = { src_v.v, mask_v.v };
			const char *out_names[] = { "last_hidden_state" };
			if (!Ok(Fn<RunFn>(kRun)(enc, NULL, in_names, ins, 2, out_names, 1, &hidden.v), error))
				return false;
		}

		std::vector<const char *> out_names;
		for (const std::string &s : dec_out)
			out_names.push_back(s.c_str());
		// "present.N.x.y" comes back as next step's "past_key_values.N.x.y"; the
		// encoder's stay those of step 0 (later steps hand back placeholders).
		std::map<std::string, std::unique_ptr<Value>> past;
		std::vector<float> enc_zero((size_t)(heads * n * head_dim), 0.0f);
		std::vector<int64_t> tokens;
		int64_t last = start;
		const int max_steps = (int)std::min<int64_t>(256, 3 * n + 10);
		for (int step = 0; step < max_steps; step++)
		{
			Value tok_v, cache_v;
			uint8 use_cache = step > 0;
			std::vector<std::unique_ptr<Value>> temp;
			std::vector<const char *> in_names;
			std::vector<const OrtValue *> ins;
			if (!MakeTensor(tok_v, &last, 8, { 1, 1 }, kInt64, error) || !MakeTensor(cache_v, &use_cache, 1, { 1 }, kBool, error))
				return false;
			for (const std::string &s : dec_in)
			{
				in_names.push_back(s.c_str());
				if (s == "input_ids")
					ins.push_back(tok_v.v);
				else if (s == "encoder_attention_mask")
					ins.push_back(mask_v.v);
				else if (s == "encoder_hidden_states")
					ins.push_back(hidden.v);
				else if (s == "use_cache_branch")
					ins.push_back(cache_v.v);
				else if (past.count(s))
					ins.push_back(past[s]->v);
				else
				{
					// Step 0: no decoder past yet; the encoder past is unused but
					// must have the source's length (a Reshape reads it).
					const bool enc_past = s.find(".encoder.") != std::string::npos;
					temp.emplace_back(new Value);
					if (!MakeTensor(*temp.back(), enc_past ? enc_zero.data() : NULL, enc_past ? enc_zero.size() * 4 : 0,
					                { 1, heads, enc_past ? n : 0, head_dim }, kFloat, error))
						return false;
					ins.push_back(temp.back()->v);
				}
			}
			std::vector<OrtValue *> outs(out_names.size(), NULL);
			const bool ran = Ok(Fn<RunFn>(kRun)(dec, NULL, in_names.data(), ins.data(), ins.size(), out_names.data(), out_names.size(),
			                                    outs.data()), error);
			// Everything handed back is owned from here, used or not.
			std::vector<std::unique_ptr<Value>> owned;
			for (OrtValue *v : outs)
			{
				owned.emplace_back(new Value);
				owned.back()->v = v;
			}
			if (!ran)
				return false;

			float *logits = NULL;
			const std::vector<int64_t> ls = Shape(owned[0]->v);
			if (ls.size() != 3 || !Ok(Fn<GetTensorMutableDataFn>(kGetTensorMutableData)(owned[0]->v, (void **)&logits), error))
				return false;
			const int64_t V = ls[2];
			const float *l = logits + (size_t)(ls[1] - 1) * (size_t)V;
			int64_t best = -1;
			for (int64_t k = 0; k < V; k++)
				if (k != pad && (best < 0 || l[k] > l[best]))   // pad is never said (bad_words_ids)
					best = k;
			if (best < 0 || best == eos)
				break;
			tokens.push_back(best);
			last = best;
			// Going round: the same 1-4 tokens four times over ends it, said once.
			bool loop = false;
			for (size_t p = 1; p <= 4 && !loop; p++)
				if (tokens.size() >= 4 * p)
				{
					loop = true;
					for (size_t k = 0; k < 3 * p && loop; k++)
						loop = tokens[tokens.size() - 1 - k] == tokens[tokens.size() - 1 - k - p];
					if (loop)
						tokens.resize(tokens.size() - 3 * p);
				}
			if (loop)
				break;

			for (size_t k = 1; k < dec_out.size(); k++)
			{
				const std::string &name = dec_out[k];
				if (name.compare(0, 8, "present.") != 0)
					continue;
				const std::string key = "past_key_values." + name.substr(8);
				if (step > 0 && name.find(".encoder.") != std::string::npos)
					continue;
				past[key] = std::move(owned[k]);
			}
		}
		out = tok.Decode(tokens);
		return true;
	}
};

std::mutex g_lock;   // the loaded packs; PackTranslate runs on the worker
std::map<std::string, std::unique_ptr<Model>> g_models;

bool IsCjk(uint32 c)
{
	return (c >= 0x3040 && c <= 0x30FF) || (c >= 0x3400 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFF00 && c <= 0xFFEF) ||
	       (c >= 0xAC00 && c <= 0xD7AF) || (c >= 0x3000 && c <= 0x303F);
}

// A passage as sentences: after 。！？ (or .!? and a space); its lines joined
// as one text first (with a space unless it is written without them).
std::vector<std::string> Sentences(const std::string &text)
{
	const std::wstring w = FromUtf8(text);
	bool cjk = false;
	for (wchar_t c : w)
		cjk |= IsCjk(c);
	std::wstring joined;
	for (wchar_t c : w)
		if (c == L'\n' || c == L'\r')
		{
			if (!cjk && !joined.empty() && joined.back() != L' ')
				joined += L' ';
		}
		else
			joined += c;
	std::vector<std::string> out;
	std::wstring cur;
	for (size_t i = 0; i < joined.size(); i++)
	{
		const wchar_t c = joined[i];
		cur += c;
		const bool full_stop = c == 0x3002 || c == 0xFF01 || c == 0xFF1F || c == 0xFF0E;
		const bool latin_stop = (c == L'.' || c == L'!' || c == L'?') && (i + 1 == joined.size() || joined[i + 1] == L' ');
		// Closing quotes and brackets stay with their sentence.
		const bool closer_next = i + 1 < joined.size() && (joined[i + 1] == 0x300D || joined[i + 1] == 0x300F || joined[i + 1] == L')' ||
		                                                   joined[i + 1] == 0xFF09 || joined[i + 1] == L'"');
		if ((full_stop || latin_stop) && !closer_next)
		{
			out.push_back(ToUtf8(cur));
			cur.clear();
		}
	}
	if (!cur.empty())
		out.push_back(ToUtf8(cur));
	for (std::string &s : out)
	{
		const size_t a = s.find_first_not_of(' ');
		s = a == std::string::npos ? std::string() : s.substr(a);
	}
	out.erase(std::remove_if(out.begin(), out.end(), [](const std::string &s) { return s.empty(); }), out.end());
	return out;
}

}   // namespace

bool PackTranslate(const std::vector<const PackInfo *> &route, int threads, const std::vector<std::string> &in,
                   std::vector<std::string> &out, std::wstring &error)
{
	std::lock_guard<std::mutex> lock(g_lock);
	out = in;
	if (route.empty())
		return true;
	if (!LoadRuntime(error))
		return false;
	// The route's packs stay loaded; others go (each holds ~350 MB).
	for (auto it = g_models.begin(); it != g_models.end();)
	{
		const bool used = std::any_of(route.begin(), route.end(), [&](const PackInfo *p) { return it->first == p->id; });
		it = used ? std::next(it) : g_models.erase(it);
	}
	for (const PackInfo *p : route)
	{
		if (g_models.count(p->id))
			continue;
		if (!PackInstalled(*p))
		{
			error = L"the " + FromUtf8(p->id) + L" translation pack isn't downloaded (Video > Translate > Settings)";
			return false;
		}
		std::unique_ptr<Model> m(new Model);
		if (!m->Load(*p, std::max(1, threads), error))
			return false;
		g_models[p->id] = std::move(m);
	}
	for (const PackInfo *p : route)
	{
		Model &m = *g_models[p->id];
		const bool cjk_out = !strcmp(p->to, "zh") || !strcmp(p->to, "ja");
		for (std::string &text : out)
		{
			std::string joined;
			for (const std::string &s : Sentences(text))
			{
				std::string t;
				if (!m.Translate(s, t, error))
					return false;
				if (!t.empty())
					joined += (joined.empty() || cjk_out ? "" : " ") + t;
			}
			text = joined;
		}
	}
	return true;
}

void PackUnload()
{
	std::lock_guard<std::mutex> lock(g_lock);
	g_models.clear();
}

}
