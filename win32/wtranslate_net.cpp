// Video > Translate: downloads (resumable, SHA-256 checked), unpacking the
// llama.cpp zips, and llama-server as a child process spoken to over HTTP on
// 127.0.0.1. winsock2.h has to come before windows.h.

#ifndef NOMINMAX
#define NOMINMAX 1
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include "wtranslate_internal.h"

#include <bcrypt.h>
#include <wininet.h>
#include <winioctl.h>
#include <memory>
#include <mutex>
#include <stdio.h>
#include <string.h>
#include <thread>

#include "../unzip/unzip.h"
#include "../unzip/iowin32.h"

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "wininet.lib")
#pragma comment(lib, "bcrypt.lib")

namespace WinTr
{

static uint64 FileSize64(const std::wstring &path)
{
	WIN32_FILE_ATTRIBUTE_DATA a;
	if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a))
		return 0;
	return ((uint64)a.nFileSizeHigh << 32) | a.nFileSizeLow;
}

static void MakeDirs(const std::wstring &dir)
{
	for (size_t i = 0; i < dir.size(); i++)
		if ((dir[i] == L'\\' || dir[i] == L'/') && i > 2)
			CreateDirectoryW(dir.substr(0, i).c_str(), NULL);
	CreateDirectoryW(dir.c_str(), NULL);
}

static std::wstring ParentDir(const std::wstring &path)
{
	size_t slash = path.find_last_of(L"\\/");
	return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

static std::wstring WinError(DWORD code)
{
	wchar_t *msg = NULL;
	HMODULE wininet = GetModuleHandleW(L"wininet.dll");
	DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
	if (code >= INTERNET_ERROR_BASE && code <= INTERNET_ERROR_LAST && wininet)
		flags |= FORMAT_MESSAGE_FROM_HMODULE;
	FormatMessageW(flags, wininet, code, 0, (LPWSTR)&msg, 0, NULL);
	std::wstring s = msg ? msg : (L"error " + std::to_wstring(code));
	if (msg)
		LocalFree(msg);
	while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r' || s.back() == L' ' || s.back() == L'.'))
		s.pop_back();
	return s;
}

static bool Sha256File(const std::wstring &path, uint64 total, const Progress &progress, std::string &hex)
{
	BCRYPT_ALG_HANDLE alg = NULL;
	BCRYPT_HASH_HANDLE hash = NULL;
	if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) != 0)
		return false;
	bool ok = BCryptCreateHash(alg, &hash, NULL, 0, NULL, 0, 0) == 0;
	HANDLE f = ok ? CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL)
	              : INVALID_HANDLE_VALUE;
	ok = ok && f != INVALID_HANDLE_VALUE;
	std::vector<uint8> buf(4 << 20);
	uint64 done = 0;
	while (ok)
	{
		DWORD got = 0;
		if (!ReadFile(f, buf.data(), (DWORD)buf.size(), &got, NULL))
			ok = false;
		else if (got == 0)
			break;
		else
		{
			ok = BCryptHashData(hash, buf.data(), got, 0) == 0;
			done += got;
			if (progress && !progress(PHASE_VERIFY, done, total))
				ok = false;
		}
	}
	if (f != INVALID_HANDLE_VALUE)
		CloseHandle(f);
	uint8 digest[32];
	if (ok)
		ok = BCryptFinishHash(hash, digest, sizeof(digest), 0) == 0;
	if (hash)
		BCryptDestroyHash(hash);
	BCryptCloseAlgorithmProvider(alg, 0);
	if (ok)
	{
		static const char hexd[] = "0123456789abcdef";
		hex.clear();
		for (uint8 b : digest)
		{
			hex += hexd[b >> 4];
			hex += hexd[b & 15];
		}
	}
	return ok;
}

static HINTERNET OpenSession()
{
	// WinINet allows two connections per server unless told otherwise.
	DWORD conns = 16;
	InternetSetOptionW(NULL, INTERNET_OPTION_MAX_CONNS_PER_SERVER, &conns, sizeof(conns));
	InternetSetOptionW(NULL, INTERNET_OPTION_MAX_CONNS_PER_1_0_SERVER, &conns, sizeof(conns));
	HINTERNET net = InternetOpenW(L"SuperSnes9x", INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);
	if (net)
	{
		DWORD timeout = 30000;
		InternetSetOptionW(net, INTERNET_OPTION_CONNECT_TIMEOUT, &timeout, sizeof(timeout));
		InternetSetOptionW(net, INTERNET_OPTION_RECEIVE_TIMEOUT, &timeout, sizeof(timeout));
	}
	return net;
}

static HINTERNET OpenRange(HINTERNET net, const char *url, uint64 from, uint64 to_incl, DWORD &status)
{
	std::wstring headers = L"Range: bytes=" + std::to_wstring(from) + L"-" + std::to_wstring(to_incl) + L"\r\n";
	HINTERNET u = InternetOpenUrlW(net, FromUtf8(url).c_str(), headers.c_str(), (DWORD)headers.size(),
	                               INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_NO_UI |
	                               INTERNET_FLAG_NO_COOKIES, 0);
	status = 0;
	if (u)
	{
		DWORD len = sizeof(status);
		HttpQueryInfoW(u, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &len, NULL);
	}
	return u;
}

static const char *const kHfHosts[] = { "huggingface.co", "hf-mirror.com" };

static std::string WithHost(const char *url, const char *host)
{
	static const char prefix[] = "https://huggingface.co/";
	if (strncmp(url, prefix, sizeof(prefix) - 1))
		return url;
	return std::string("https://") + host + "/" + (url + sizeof(prefix) - 1);
}

// Bytes per second over the first few MB, or 0 when the server fails.
static double ProbeSpeed(const std::string &url)
{
	HINTERNET net = OpenSession();
	if (!net)
		return 0;
	const ULONGLONG t0 = GetTickCount64();
	DWORD status = 0;
	HINTERNET u = OpenRange(net, url.c_str(), 0, (6 << 20) - 1, status);
	uint64 got_total = 0;
	if (u && (status == 206 || status == 200))
	{
		std::vector<uint8> buf(256 << 10);
		while (GetTickCount64() - t0 < 4000)
		{
			DWORD got = 0;
			if (!InternetReadFile(u, buf.data(), (DWORD)buf.size(), &got) || got == 0)
				break;
			got_total += got;
		}
	}
	if (u)
		InternetCloseHandle(u);
	InternetCloseHandle(net);
	const double secs = std::max(0.001, (GetTickCount64() - t0) / 1000.0);
	return got_total ? got_total / secs : 0;
}

std::string ModelUrl(const char *url, int source, std::string &host)
{
	if (strncmp(url, "https://huggingface.co/", 23))
	{
		host.clear();
		return url;
	}
	if (source == SOURCE_HF || source == SOURCE_HF_MIRROR)
	{
		host = kHfHosts[source == SOURCE_HF ? 0 : 1];
		return WithHost(url, host.c_str());
	}
	double best = -1;
	host = kHfHosts[0];
	for (const char *h : kHfHosts)
	{
		const double speed = ProbeSpeed(WithHost(url, h));
		if (speed > best)
		{
			best = speed;
			host = h;
		}
	}
	return WithHost(url, host.c_str());
}

// Big files come down over several connections at once into a sparse file,
// each part's progress kept beside it so a stop resumes. 1 = done, 0 = failed
// or stopped (resumable), -1 = not possible here: use one connection.
static int SegmentedDownload(const RemoteFile &f, const std::wstring &part, const Progress &progress, std::wstring &error)
{
	const std::wstring seg_path = part + L".seg";
	struct Seg
	{
		uint64 start, end;
		std::atomic<uint64> done{ 0 };
	};
	const int kSegs = 4;
	std::vector<std::unique_ptr<Seg>> segs;

	FILE *sf = _wfopen(seg_path.c_str(), L"rb");
	if (sf)
	{
		char head[128] = {};
		unsigned long long size = 0;
		if (fgets(head, sizeof(head), sf) && sscanf(head, "v1 %llu", &size) == 1 && size == f.size &&
		    strstr(head, f.sha256) && FileSize64(part) == f.size)
		{
			unsigned long long s, e, d;
			while (fscanf(sf, "%llu %llu %llu", &s, &e, &d) == 3)
			{
				segs.push_back(std::make_unique<Seg>());
				segs.back()->start = s;
				segs.back()->end = e;
				segs.back()->done = std::min<unsigned long long>(d, e - s);
			}
		}
		fclose(sf);
	}
	if (segs.empty())
	{
		DeleteFileW(part.c_str());
		HANDLE h = CreateFileW(part.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
		if (h == INVALID_HANDLE_VALUE)
		{
			error = WinError(GetLastError());
			return 0;
		}
		// Sparse, so writing at the end doesn't first fill gigabytes with zeros
		// (FAT/exFAT drives can't: one connection there).
		DWORD ret = 0;
		FILE_SET_SPARSE_BUFFER sparse = { TRUE };
		LARGE_INTEGER size;
		size.QuadPart = (LONGLONG)f.size;
		const bool ok = DeviceIoControl(h, FSCTL_SET_SPARSE, &sparse, sizeof(sparse), NULL, 0, &ret, NULL) &&
		                SetFilePointerEx(h, size, NULL, FILE_BEGIN) && SetEndOfFile(h);
		CloseHandle(h);
		if (!ok)
		{
			DeleteFileW(part.c_str());
			return -1;
		}
		const uint64 step = (f.size + kSegs - 1) / kSegs;
		for (int i = 0; i < kSegs; i++)
		{
			segs.push_back(std::make_unique<Seg>());
			segs.back()->start = std::min<uint64>(f.size, i * step);
			segs.back()->end = std::min<uint64>(f.size, (i + 1) * step);
		}
	}

	auto save = [&]() {
		FILE *o = _wfopen(seg_path.c_str(), L"wb");
		if (!o)
			return;
		fprintf(o, "v1 %llu %s\n", (unsigned long long)f.size, f.sha256);
		for (auto &s : segs)
			fprintf(o, "%llu %llu %llu\n", (unsigned long long)s->start, (unsigned long long)s->end, (unsigned long long)s->done.load());
		fclose(o);
	};
	save();

	HANDLE file = CreateFileW(part.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	HINTERNET net = file != INVALID_HANDLE_VALUE ? OpenSession() : NULL;
	if (!net)
	{
		error = WinError(GetLastError());
		if (file != INVALID_HANDLE_VALUE)
			CloseHandle(file);
		return 0;
	}

	std::atomic<bool> stop{ false }, no_range{ false }, failed{ false };
	std::atomic<int> running{ 0 };
	std::mutex err_lock;
	std::wstring first_err;
	std::vector<std::thread> threads;
	for (auto &sp : segs)
	{
		Seg *s = sp.get();
		if (s->start + s->done >= s->end)
			continue;
		running++;
		threads.emplace_back([&, s] {
			std::vector<uint8> buf(512 << 10);
			for (int attempt = 0; attempt < 4 && !stop && s->start + s->done < s->end; attempt++)
			{
				if (attempt)
					Sleep(1000 * attempt);
				DWORD status = 0;
				HINTERNET u = OpenRange(net, f.url, s->start + s->done, s->end - 1, status);
				if (!u || status != 206)
				{
					if (u && status == 200)
						no_range = stop = true;   // the server ignores ranges
					std::lock_guard<std::mutex> lock(err_lock);
					if (first_err.empty())
						first_err = u ? L"HTTP " + std::to_wstring(status) : WinError(GetLastError());
					if (u)
						InternetCloseHandle(u);
					continue;
				}
				while (!stop && s->start + s->done < s->end)
				{
					DWORD got = 0;
					if (!InternetReadFile(u, buf.data(), (DWORD)buf.size(), &got) || got == 0)
						break;
					const uint64 left = s->end - s->start - s->done;
					got = (DWORD)std::min<uint64>(got, left);
					OVERLAPPED ov = {};
					const uint64 at = s->start + s->done;
					ov.Offset = (DWORD)at;
					ov.OffsetHigh = (DWORD)(at >> 32);
					DWORD wrote = 0;
					if (!WriteFile(file, buf.data(), got, &wrote, &ov) || wrote != got)
					{
						std::lock_guard<std::mutex> lock(err_lock);
						first_err = WinError(GetLastError());
						stop = true;
						break;
					}
					s->done += got;
				}
				InternetCloseHandle(u);
			}
			if (s->start + s->done < s->end && !stop)
			{
				failed = true;
				stop = true;
			}
			running--;
		});
	}

	bool cancelled = false;
	ULONGLONG last_save = GetTickCount64();
	while (running > 0)
	{
		Sleep(100);
		uint64 total = 0;
		for (auto &s : segs)
			total += s->done;
		if (progress && !progress(PHASE_DOWNLOAD, total, f.size) && !cancelled)
		{
			cancelled = true;
			stop = true;
		}
		if (GetTickCount64() - last_save > 1000)
		{
			save();
			last_save = GetTickCount64();
		}
	}
	for (std::thread &t : threads)
		t.join();
	CloseHandle(file);
	InternetCloseHandle(net);

	if (no_range)
	{
		DeleteFileW(part.c_str());
		DeleteFileW(seg_path.c_str());
		return -1;
	}
	save();
	uint64 total = 0;
	for (auto &s : segs)
		total += s->done;
	if (cancelled)
	{
		error.clear();
		return 0;
	}
	if (total < f.size)
	{
		std::lock_guard<std::mutex> lock(err_lock);
		error = first_err.empty() ? L"the download stopped early; try again to resume it" : first_err;
		return 0;
	}
	DeleteFileW(seg_path.c_str());
	return 1;
}

bool Download(const RemoteFile &f, const std::wstring &dest, const Progress &progress, std::wstring &error)
{
	MakeDirs(ParentDir(dest));
	const std::wstring part = dest + L".part";
	uint64 have = FileSize64(part);
	if (have > f.size)
	{
		DeleteFileW(part.c_str());
		DeleteFileW((part + L".seg").c_str());
		have = 0;
	}

	// Several connections for big files: one alone is often held back far
	// from the server. A part file from a one-connection download carries on.
	const bool seg_state = GetFileAttributesW((part + L".seg").c_str()) != INVALID_FILE_ATTRIBUTES;
	if (seg_state || (have == 0 && f.size >= (64ull << 20)))
	{
		const int r = SegmentedDownload(f, part, progress, error);
		if (r == 0)
			return false;
		have = r == 1 ? f.size : 0;
	}

	for (int attempt = 0; have < f.size && attempt < 2; attempt++)
	{
		HINTERNET net = InternetOpenW(L"SuperSnes9x", INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);
		if (!net)
		{
			error = WinError(GetLastError());
			return false;
		}
		DWORD timeout = 30000;
		InternetSetOptionW(net, INTERNET_OPTION_CONNECT_TIMEOUT, &timeout, sizeof(timeout));
		InternetSetOptionW(net, INTERNET_OPTION_RECEIVE_TIMEOUT, &timeout, sizeof(timeout));

		std::wstring headers;
		if (have)
			headers = L"Range: bytes=" + std::to_wstring(have) + L"-\r\n";
		HINTERNET url = InternetOpenUrlW(net, FromUtf8(f.url).c_str(), headers.empty() ? NULL : headers.c_str(),
		                                 (DWORD)headers.size(),
		                                 INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_NO_UI |
		                                 INTERNET_FLAG_NO_COOKIES, 0);
		if (!url)
		{
			error = WinError(GetLastError());
			InternetCloseHandle(net);
			return false;
		}

		DWORD status = 0, len = sizeof(status);
		HttpQueryInfoW(url, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &len, NULL);
		bool append = false;
		if (status == 206 && have)
			append = true;
		else if (status == 200)
			have = 0;   // no resume from this server: start over
		else if (status == 416 && have)
		{
			// Range past the end: the part file is bad, retry from scratch.
			InternetCloseHandle(url);
			InternetCloseHandle(net);
			DeleteFileW(part.c_str());
			have = 0;
			continue;
		}
		else
		{
			error = L"HTTP " + std::to_wstring(status);
			InternetCloseHandle(url);
			InternetCloseHandle(net);
			return false;
		}

		HANDLE out = CreateFileW(part.c_str(), GENERIC_WRITE, FILE_SHARE_READ, NULL, append ? OPEN_ALWAYS : CREATE_ALWAYS,
		                         FILE_ATTRIBUTE_NORMAL, NULL);
		if (out == INVALID_HANDLE_VALUE)
		{
			error = WinError(GetLastError());
			InternetCloseHandle(url);
			InternetCloseHandle(net);
			return false;
		}
		if (append)
		{
			LARGE_INTEGER zero = {};
			SetFilePointerEx(out, zero, NULL, FILE_END);
		}

		std::vector<uint8> buf(1 << 20);
		bool ok = true, cancelled = false;
		for (;;)
		{
			DWORD got = 0;
			if (!InternetReadFile(url, buf.data(), (DWORD)buf.size(), &got))
			{
				error = WinError(GetLastError());
				ok = false;
				break;
			}
			if (got == 0)
				break;
			DWORD wrote = 0;
			if (!WriteFile(out, buf.data(), got, &wrote, NULL) || wrote != got)
			{
				error = WinError(GetLastError());
				ok = false;
				break;
			}
			have += got;
			if (have > f.size)
			{
				error = L"the server sent more than expected";
				ok = false;
				break;
			}
			if (progress && !progress(PHASE_DOWNLOAD, have, f.size))
			{
				cancelled = true;
				ok = false;
				break;
			}
		}
		CloseHandle(out);
		InternetCloseHandle(url);
		InternetCloseHandle(net);
		if (cancelled)
		{
			error.clear();   // the part file stays, to resume
			return false;
		}
		if (!ok)
			return false;
		if (have < f.size)
		{
			error = L"the download stopped early; try again to resume it";
			return false;
		}
	}

	std::string hex;
	if (!Sha256File(part, f.size, progress, hex))
	{
		error = L"could not check the file";
		return false;
	}
	if (hex != f.sha256)
	{
		DeleteFileW(part.c_str());
		error = L"the file arrived damaged (checksum mismatch); try again";
		return false;
	}
	if (!MoveFileExW(part.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING))
	{
		error = WinError(GetLastError());
		return false;
	}
	return true;
}

bool Unzip(const std::wstring &zip, const std::wstring &dir, std::wstring &error)
{
	zlib_filefunc64_def ff;
	fill_win32_filefunc64W(&ff);
	unzFile uz = unzOpen2_64(zip.c_str(), &ff);
	if (!uz)
	{
		error = L"could not open " + zip;
		return false;
	}
	MakeDirs(dir);
	bool ok = true;
	std::vector<char> buf(1 << 20);
	for (int r = unzGoToFirstFile(uz); r == UNZ_OK && ok; r = unzGoToNextFile(uz))
	{
		unz_file_info64 info;
		char name[1024];
		if (unzGetCurrentFileInfo64(uz, &info, name, sizeof(name), NULL, 0, NULL, 0) != UNZ_OK)
		{
			ok = false;
			break;
		}
		const UINT cp = (info.flag & (1 << 11)) ? CP_UTF8 : CP_OEMCP;
		wchar_t wname[1024];
		int n = MultiByteToWideChar(cp, 0, name, -1, wname, ARRAYSIZE(wname));
		if (n <= 0)
			continue;
		std::wstring rel = wname;
		for (wchar_t &c : rel)
			if (c == L'/')
				c = L'\\';
		// Nothing may land outside the folder.
		if (rel.empty() || rel[0] == L'\\' || rel.find(L':') != std::wstring::npos || rel.find(L"..") != std::wstring::npos)
			continue;
		if (rel.back() == L'\\')
		{
			MakeDirs(dir + L"\\" + rel.substr(0, rel.size() - 1));
			continue;
		}
		const std::wstring path = dir + L"\\" + rel;
		MakeDirs(ParentDir(path));
		if (unzOpenCurrentFile(uz) != UNZ_OK)
		{
			ok = false;
			break;
		}
		HANDLE out = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
		if (out == INVALID_HANDLE_VALUE)
		{
			error = path + L": " + WinError(GetLastError());
			ok = false;
		}
		while (ok)
		{
			int got = unzReadCurrentFile(uz, buf.data(), (unsigned)buf.size());
			if (got < 0)
			{
				error = L"the zip is damaged";
				ok = false;
			}
			if (got <= 0)
				break;
			DWORD wrote = 0;
			if (!WriteFile(out, buf.data(), (DWORD)got, &wrote, NULL) || wrote != (DWORD)got)
			{
				error = path + L": " + WinError(GetLastError());
				ok = false;
			}
		}
		if (out != INVALID_HANDLE_VALUE)
			CloseHandle(out);
		unzCloseCurrentFile(uz);
	}
	unzClose(uz);
	return ok;
}

static void InitSockets()
{
	static bool done = false;
	if (!done)
	{
		WSADATA wsa;
		done = WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
	}
}

static int FreePort()
{
	InitSockets();
	SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (s == INVALID_SOCKET)
		return 0;
	sockaddr_in a = {};
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	a.sin_port = 0;
	int port = 0;
	int len = sizeof(a);
	if (bind(s, (sockaddr *)&a, sizeof(a)) == 0 && getsockname(s, (sockaddr *)&a, &len) == 0)
		port = ntohs(a.sin_port);
	closesocket(s);
	return port;
}

std::string LastLogLines(const std::wstring &log, int lines)
{
	HANDLE f = CreateFileW(log.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
	if (f == INVALID_HANDLE_VALUE)
		return std::string();
	LARGE_INTEGER size;
	GetFileSizeEx(f, &size);
	const LONGLONG tail = std::min<LONGLONG>(size.QuadPart, 4096);
	LARGE_INTEGER pos;
	pos.QuadPart = size.QuadPart - tail;
	SetFilePointerEx(f, pos, NULL, FILE_BEGIN);
	std::string text((size_t)tail, '\0');
	DWORD got = 0;
	ReadFile(f, &text[0], (DWORD)tail, &got, NULL);
	CloseHandle(f);
	text.resize(got);

	std::vector<std::string> all;
	size_t start = 0;
	while (start < text.size())
	{
		size_t nl = text.find('\n', start);
		std::string l = text.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
		while (!l.empty() && (l.back() == '\r' || l.back() == ' '))
			l.pop_back();
		if (!l.empty())
			all.push_back(l);
		if (nl == std::string::npos)
			break;
		start = nl + 1;
	}
	std::string out;
	for (size_t i = all.size() > (size_t)lines ? all.size() - lines : 0; i < all.size(); i++)
		out += all[i] + "\n";
	return out;
}

bool Server::Start(const std::wstring &exe, const std::wstring &args, const std::wstring &log,
                   const std::function<bool()> &cancelled, std::wstring &error)
{
	Stop();
	port_ = FreePort();
	if (!port_)
	{
		error = L"no free local port";
		return false;
	}

	std::wstring cmd = L"\"" + exe + L"\" " + args + L" --host 127.0.0.1 --port " + std::to_wstring(port_);
	std::vector<wchar_t> cmdbuf(cmd.begin(), cmd.end());
	cmdbuf.push_back(0);

	// Dies with us, whatever way we go.
	job_ = CreateJobObjectW(NULL, NULL);
	if (job_)
	{
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {};
		li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &li, sizeof(li));
	}

	SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
	HANDLE logh = CreateFileW(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, CREATE_ALWAYS,
	                          FILE_ATTRIBUTE_NORMAL, NULL);

	// Only the log handle is inherited.
	SIZE_T attr_size = 0;
	InitializeProcThreadAttributeList(NULL, 1, 0, &attr_size);
	std::vector<BYTE> attr_buf(attr_size);
	auto *attrs = (LPPROC_THREAD_ATTRIBUTE_LIST)attr_buf.data();
	bool have_attrs = logh != INVALID_HANDLE_VALUE && InitializeProcThreadAttributeList(attrs, 1, 0, &attr_size) &&
	                  UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &logh, sizeof(logh), NULL, NULL);

	STARTUPINFOEXW si = {};
	si.StartupInfo.cb = sizeof(si);
	si.StartupInfo.dwFlags = STARTF_USESHOWWINDOW;
	si.StartupInfo.wShowWindow = SW_HIDE;
	if (have_attrs)
	{
		si.StartupInfo.dwFlags |= STARTF_USESTDHANDLES;
		si.StartupInfo.hStdOutput = logh;
		si.StartupInfo.hStdError = logh;
		si.lpAttributeList = attrs;
	}

	PROCESS_INFORMATION pi = {};
	const std::wstring cwd = ParentDir(exe);
	BOOL created = CreateProcessW(exe.c_str(), cmdbuf.data(), NULL, NULL, have_attrs ? TRUE : FALSE,
	                              CREATE_NO_WINDOW | CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS |
	                              (have_attrs ? EXTENDED_STARTUPINFO_PRESENT : 0),
	                              NULL, cwd.c_str(), &si.StartupInfo, &pi);
	if (have_attrs)
		DeleteProcThreadAttributeList(attrs);
	if (logh != INVALID_HANDLE_VALUE)
		CloseHandle(logh);
	if (!created)
	{
		error = L"could not start llama-server: " + WinError(GetLastError());
		Stop();
		return false;
	}
	if (job_)
		AssignProcessToJobObject(job_, pi.hProcess);
	ResumeThread(pi.hThread);
	CloseHandle(pi.hThread);
	process_ = pi.hProcess;

	// Loading a model takes from a second to minutes (a big one off a hard disk).
	const ULONGLONG t0 = GetTickCount64();
	for (;;)
	{
		if (cancelled && cancelled())
		{
			Stop();
			error.clear();
			return false;
		}
		if (!Alive())
		{
			std::string tail = LastLogLines(log, 6);
			error = L"llama-server stopped:\n" + FromUtf8(tail);
			Stop();
			return false;
		}
		std::string resp;
		if (Request("GET", "/health", std::string(), resp, 2000) == 200)
			break;
		if (GetTickCount64() - t0 > 15 * 60 * 1000)
		{
			error = L"llama-server did not get ready";
			Stop();
			return false;
		}
		Sleep(250);
	}
	args_ = args;
	return true;
}

void Server::Stop()
{
	Abort();
	if (process_)
	{
		TerminateProcess(process_, 0);
		WaitForSingleObject(process_, 5000);
		CloseHandle(process_);
		process_ = NULL;
	}
	if (job_)
	{
		CloseHandle(job_);
		job_ = NULL;
	}
	args_.clear();
}

bool Server::Alive() const
{
	return process_ && WaitForSingleObject(process_, 0) == WAIT_TIMEOUT;
}

void Server::Abort()
{
	const uintptr_t s = socket_.load();
	if (s != (uintptr_t)INVALID_SOCKET)
		shutdown((SOCKET)s, SD_BOTH);
}

int Server::Request(const char *method, const char *path, const std::string &body, std::string &response, int timeout_ms)
{
	response.clear();
	if (!port_)
		return 0;
	InitSockets();
	SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (s == INVALID_SOCKET)
		return 0;
	socket_ = (uintptr_t)s;
	DWORD tv = (DWORD)timeout_ms;
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tv, sizeof(tv));
	setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&tv, sizeof(tv));

	sockaddr_in a = {};
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	a.sin_port = htons((u_short)port_);
	std::string raw;
	int status = 0;
	if (connect(s, (sockaddr *)&a, sizeof(a)) == 0)
	{
		std::string req = std::string(method) + " " + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n";
		if (strcmp(method, "GET"))
			req += "Content-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) + "\r\n";
		req += "\r\n";
		req += body;
		bool sent = true;
		for (size_t off = 0; off < req.size();)
		{
			int n = send(s, req.data() + off, (int)std::min<size_t>(req.size() - off, 1 << 20), 0);
			if (n <= 0)
			{
				sent = false;
				break;
			}
			off += n;
		}
		char buf[16384];
		while (sent)
		{
			int n = recv(s, buf, sizeof(buf), 0);
			if (n <= 0)
				break;
			raw.append(buf, n);
		}
	}
	socket_ = (uintptr_t)INVALID_SOCKET;
	closesocket(s);

	const size_t head_end = raw.find("\r\n\r\n");
	if (raw.compare(0, 5, "HTTP/") != 0 || head_end == std::string::npos)
		return 0;
	const size_t sp = raw.find(' ');
	status = atoi(raw.c_str() + sp + 1);
	std::string head = raw.substr(0, head_end);
	for (char &c : head)
		c = (char)tolower((unsigned char)c);
	std::string bodyin = raw.substr(head_end + 4);
	if (head.find("transfer-encoding: chunked") != std::string::npos)
	{
		size_t pos = 0;
		while (pos < bodyin.size())
		{
			size_t eol = bodyin.find("\r\n", pos);
			if (eol == std::string::npos)
				break;
			const size_t n = strtoul(bodyin.c_str() + pos, NULL, 16);
			if (n == 0)
				break;
			response.append(bodyin, eol + 2, n);
			pos = eol + 2 + n + 2;
		}
	}
	else
		response.swap(bodyin);
	return status;
}

}
