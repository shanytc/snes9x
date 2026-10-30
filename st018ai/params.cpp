// Parameter file loader (spec/README.md "Parameter file", spec/PARAMS.md).
#include "st018ai.h"

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <type_traits>

namespace st018 {

// PARAMS.md: 116 parameters, 18591 values in total.
#define ST018_ONE(name, type, dims) +1
#define ST018_CNT(name, type, dims) +(int)(sizeof(Params::name) / sizeof(type))
static_assert(0 ST018_PARAM_LIST(ST018_ONE) == 116, "parameter count differs from PARAMS.md");
static_assert(0 ST018_PARAM_LIST(ST018_CNT) == 18591, "value count differs from PARAMS.md");
#undef ST018_ONE
#undef ST018_CNT

namespace {

struct ParamSlot {
	const char *name;
	void *data;
	int count;
	int elemBytes;
	bool isSigned;
};

template <typename T> void Store(void *data, int i, long long v) { static_cast<T *>(data)[i] = (T)v; }

void StoreValue(const ParamSlot &s, int i, long long v)
{
	switch (s.elemBytes) {
	case 1: if (s.isSigned) Store<int8_t>(s.data, i, v); else Store<uint8_t>(s.data, i, v); break;
	case 4: if (s.isSigned) Store<int32_t>(s.data, i, v); else Store<uint32_t>(s.data, i, v); break;
	default: break;
	}
}

// Accepts either the signed or the unsigned reading of the element's bit width.
bool InRange(const ParamSlot &s, long long v)
{
	int bits = s.elemBytes * 8;
	long long lo = -(1LL << (bits - 1));
	long long hi = (1LL << bits) - 1;
	return v >= lo && v <= hi;
}

} // namespace

bool Params::Load(const std::string &path, std::string &err)
{
	std::ifstream in(path.c_str());
	if (!in) {
		err = "cannot open parameter file " + path;
		return false;
	}
	return LoadFrom(in, err);
}

bool Params::LoadText(const char *text, std::string &err)
{
	std::istringstream in(text);
	return LoadFrom(in, err);
}

bool Params::LoadFrom(std::istream &in, std::string &err)
{
	std::vector<ParamSlot> slots;
#define ST018_SLOT(name, type, dims) \
	slots.push_back({"PARAM_" #name, (void *)&name, (int)(sizeof(name) / sizeof(type)), (int)sizeof(type), \
		std::is_signed<type>::value});
	ST018_PARAM_LIST(ST018_SLOT)
#undef ST018_SLOT

	std::map<std::string, const ParamSlot *> byName;
	for (const ParamSlot &s : slots)
		byName[s.name] = &s;

	// Tokenise: a PARAM_ token starts an entry, numbers follow it.
	std::map<std::string, std::vector<long long>> values;
	std::string line, cur;
	std::ostringstream errs;
	int lineNo = 0;
	while (std::getline(in, line)) {
		lineNo++;
		size_t hash = line.find('#');
		if (hash != std::string::npos)
			line.erase(hash);
		std::istringstream ls(line);
		std::string tok;
		while (ls >> tok) {
			if (tok.compare(0, 6, "PARAM_") == 0) {
				if (!byName.count(tok))
					errs << "line " << lineNo << ": unknown parameter " << tok << "\n";
				else if (values.count(tok))
					errs << "line " << lineNo << ": duplicate parameter " << tok << "\n";
				cur = tok;
				values[cur];
				continue;
			}
			if (cur.empty()) {
				errs << "line " << lineNo << ": value before any parameter name\n";
				continue;
			}
			char *end = nullptr;
			long long v = std::strtoll(tok.c_str(), &end, 10);
			if (end == tok.c_str() || *end != 0) {
				errs << "line " << lineNo << ": bad value '" << tok << "' for " << cur << "\n";
				continue;
			}
			values[cur].push_back(v);
		}
	}

	for (const ParamSlot &s : slots) {
		auto it = values.find(s.name);
		if (it == values.end()) {
			errs << "missing parameter " << s.name << "\n";
			continue;
		}
		if ((int)it->second.size() != s.count) {
			errs << s.name << ": " << it->second.size() << " values, expected " << s.count << "\n";
			continue;
		}
		for (int i = 0; i < s.count; i++) {
			long long v = it->second[i];
			if (!InRange(s, v)) {
				errs << s.name << "[" << i << "] = " << v << " does not fit its type\n";
				break;
			}
			StoreValue(s, i, v);
		}
	}
	err = errs.str();
	return err.empty();
}

bool Params::Save(const std::string &path, const std::string &header) const
{
	std::ofstream out(path.c_str());
	if (!out)
		return false;
	if (!header.empty())
		out << header;
#define ST018_SAVE(name, type, dims) \
	{ \
		out << "PARAM_" #name; \
		const type *a = (const type *)&name; \
		for (size_t i = 0; i < sizeof(name) / sizeof(type); i++) \
			out << ' ' << (long long)a[i]; \
		out << '\n'; \
	}
	ST018_PARAM_LIST(ST018_SAVE)
#undef ST018_SAVE
	return (bool)out;
}

// ---------------------------------------------------------------------------
// ParamIndex: flat element numbering for the fitter and the read tracker
// ---------------------------------------------------------------------------
const ParamIndex &ParamIndex::Get()
{
	static const ParamIndex idx = [] {
		ParamIndex x;
		static Params probe;
		x.offsetToElem.assign(sizeof(Params), -1);
#define ST018_INDEX(name, type, dims) \
	if (std::strcmp(#name, "SR_RANDOM_BITS") != 0) { \
		Entry e{#name, x.total, (int)(sizeof(probe.name) / sizeof(type)), (int)sizeof(type), \
			std::is_signed<type>::value, (size_t)((const char *)&probe.name - (const char *)&probe)}; \
		for (int i = 0; i < e.count; i++) \
			x.offsetToElem[e.offset + (size_t)i * e.elemBytes] = e.base + i; \
		x.total += e.count; \
		x.params.push_back(e); \
	}
		ST018_PARAM_LIST(ST018_INDEX)
#undef ST018_INDEX
		return x;
	}();
	return idx;
}

const ParamIndex::Entry &ParamIndex::Of(int elem) const
{
	size_t lo = 0, hi = params.size();
	while (hi - lo > 1) {
		size_t mid = (lo + hi) / 2;
		if (params[mid].base <= elem)
			lo = mid;
		else
			hi = mid;
	}
	return params[lo];
}

int64_t ParamIndex::Read(const Params &p, int elem) const
{
	const Entry &e = Of(elem);
	const char *a = (const char *)&p + e.offset + (size_t)(elem - e.base) * e.elemBytes;
	if (e.elemBytes == 1)
		return e.isSigned ? (int64_t) * (const int8_t *)a : (int64_t) * (const uint8_t *)a;
	return e.isSigned ? (int64_t) * (const int32_t *)a : (int64_t) * (const uint32_t *)a;
}

void ParamIndex::Write(Params &p, int elem, int64_t v) const
{
	const Entry &e = Of(elem);
	char *a = (char *)&p + e.offset + (size_t)(elem - e.base) * e.elemBytes;
	if (e.elemBytes == 1)
		*(uint8_t *)a = (uint8_t)v;
	else
		*(uint32_t *)a = (uint32_t)v;
}

std::string ParamIndex::Name(int elem) const
{
	const Entry &e = Of(elem);
	return std::string(e.name) + "[" + std::to_string(elem - e.base) + "]";
}

void Engine::MarkRead(const void *p) const
{
	static const ParamIndex &idx = ParamIndex::Get();
	size_t off = (size_t)((const char *)p - (const char *)&P);
	int e = off < idx.offsetToElem.size() ? idx.offsetToElem[off] : -1;
	if (e >= 0)
		readBits[e >> 6] |= 1ull << (e & 63);
}

} // namespace st018
