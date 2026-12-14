// Video > Translate: Windows' own OCR (Windows.Media.Ocr), reached through
// the WinRT ABI with combase loaded at run time, so the emulator still starts
// where it doesn't exist and nothing extra is linked.

#include "wtranslate_internal.h"

#define _HIDE_GLOBAL_ASYNC_STATUS 1
#include <roapi.h>
#include <winstring.h>
#include <windows.foundation.h>
#include <windows.globalization.h>
#include <windows.graphics.imaging.h>
#include <windows.media.ocr.h>
#include <windows.security.cryptography.h>
#include <windows.storage.streams.h>
#include <shellapi.h>

#include <math.h>
#include <mutex>
#include <thread>

namespace WinTr
{

namespace
{
namespace WF = ABI::Windows::Foundation;
namespace WG = ABI::Windows::Globalization;
namespace WI = ABI::Windows::Graphics::Imaging;
namespace WO = ABI::Windows::Media::Ocr;

typedef HRESULT(WINAPI *RoInitializeFn)(RO_INIT_TYPE);
typedef void(WINAPI *RoUninitializeFn)();
typedef HRESULT(WINAPI *RoGetActivationFactoryFn)(HSTRING, REFIID, void **);
typedef HRESULT(WINAPI *WindowsCreateStringFn)(PCNZWCH, UINT32, HSTRING *);
typedef HRESULT(WINAPI *WindowsDeleteStringFn)(HSTRING);
typedef PCWSTR(WINAPI *WindowsGetStringRawBufferFn)(HSTRING, UINT32 *);

struct Api
{
	bool ok = false;
	RoInitializeFn RoInitialize = NULL;
	RoUninitializeFn RoUninitialize = NULL;
	RoGetActivationFactoryFn RoGetActivationFactory = NULL;
	WindowsCreateStringFn WindowsCreateString = NULL;
	WindowsDeleteStringFn WindowsDeleteString = NULL;
	WindowsGetStringRawBufferFn WindowsGetStringRawBuffer = NULL;
};

const Api &GetApi()
{
	static Api a;
	static std::once_flag once;
	std::call_once(once, [] {
		HMODULE m = LoadLibraryW(L"combase.dll");
		if (!m)
			return;
		a.RoInitialize = (RoInitializeFn)GetProcAddress(m, "RoInitialize");
		a.RoUninitialize = (RoUninitializeFn)GetProcAddress(m, "RoUninitialize");
		a.RoGetActivationFactory = (RoGetActivationFactoryFn)GetProcAddress(m, "RoGetActivationFactory");
		a.WindowsCreateString = (WindowsCreateStringFn)GetProcAddress(m, "WindowsCreateString");
		a.WindowsDeleteString = (WindowsDeleteStringFn)GetProcAddress(m, "WindowsDeleteString");
		a.WindowsGetStringRawBuffer = (WindowsGetStringRawBufferFn)GetProcAddress(m, "WindowsGetStringRawBuffer");
		a.ok = a.RoInitialize && a.RoUninitialize && a.RoGetActivationFactory && a.WindowsCreateString &&
		       a.WindowsDeleteString && a.WindowsGetStringRawBuffer;
	});
	return a;
}

template <class T> class Ptr
{
public:
	Ptr() = default;
	Ptr(const Ptr &) = delete;
	Ptr &operator=(const Ptr &) = delete;
	~Ptr() { Reset(); }
	T **Out() { Reset(); return &p; }
	T *Get() const { return p; }
	T *operator->() const { return p; }
	explicit operator bool() const { return p != NULL; }
	void Reset()
	{
		if (p)
			p->Release();
		p = NULL;
	}

private:
	T *p = NULL;
};

class HStr
{
public:
	explicit HStr(const wchar_t *s)
	{
		GetApi().WindowsCreateString(s, (UINT32)wcslen(s), &h);
	}
	~HStr()
	{
		if (h)
			GetApi().WindowsDeleteString(h);
	}
	HSTRING Get() const { return h; }

private:
	HSTRING h = NULL;
};

std::wstring TakeHString(HSTRING h)
{
	if (!h)
		return std::wstring();
	UINT32 n = 0;
	PCWSTR s = GetApi().WindowsGetStringRawBuffer(h, &n);
	std::wstring out(s ? s : L"", s ? n : 0);
	GetApi().WindowsDeleteString(h);
	return out;
}

template <class I> HRESULT Factory(const wchar_t *runtime_class, Ptr<I> &out)
{
	HStr name(runtime_class);
	return GetApi().RoGetActivationFactory(name.Get(), __uuidof(I), (void **)out.Out());
}

std::wstring Lower(std::wstring s)
{
	for (wchar_t &c : s)
		c = (wchar_t)towlower(c);
	return s;
}

bool TagMatches(const std::wstring &installed_in, const wchar_t *want_in)
{
	const std::wstring installed = Lower(installed_in), want = Lower(want_in);
	auto starts = [&](const std::wstring &p) { return installed.compare(0, p.size(), p) == 0; };
	if (want == L"zh-hans")
		return starts(L"zh-hans") || installed == L"zh-cn" || installed == L"zh-sg";
	if (want == L"zh-hant")
		return starts(L"zh-hant") || installed == L"zh-tw" || installed == L"zh-hk" || installed == L"zh-mo";
	return installed == want || starts(want + L"-");
}

std::mutex g_lang_lock;
std::vector<std::wstring> g_langs;
bool g_langs_known = false;
bool g_ocr_available = false;

void QueryLanguages()
{
	std::vector<std::wstring> langs;
	bool available = false;
	if (GetApi().ok)
	{
		// A thread of our own, so its apartment is ours to pick.
		std::thread t([&] {
			if (FAILED(GetApi().RoInitialize(RO_INIT_MULTITHREADED)))
				return;
			{
				Ptr<WO::IOcrEngineStatics> st;
				if (SUCCEEDED(Factory(L"Windows.Media.Ocr.OcrEngine", st)) && st)
				{
					available = true;
					Ptr<__FIVectorView_1_Windows__CGlobalization__CLanguage> list;
					if (SUCCEEDED(st->get_AvailableRecognizerLanguages(list.Out())) && list)
					{
						UINT32 n = 0;
						list->get_Size(&n);
						for (UINT32 i = 0; i < n; i++)
						{
							Ptr<WG::ILanguage> l;
							HSTRING tag = NULL;
							if (SUCCEEDED(list->GetAt(i, l.Out())) && l && SUCCEEDED(l->get_LanguageTag(&tag)))
								langs.push_back(TakeHString(tag));
						}
					}
				}
			}
			GetApi().RoUninitialize();
		});
		t.join();
	}
	std::lock_guard<std::mutex> lock(g_lang_lock);
	g_langs = langs;
	g_ocr_available = available;
	g_langs_known = true;
}

std::wstring ResolveTag(const wchar_t *want)
{
	if (!want)
		return std::wstring();
	for (const std::wstring &t : OcrLanguages())
		if (TagMatches(t, want))
			return t;
	return std::wstring();
}

// Per worker thread: the apartment and the engine for one language.
struct ThreadOcr
{
	bool apartment = false;
	std::wstring tag;
	Ptr<WO::IOcrEngine> engine;
	~ThreadOcr()
	{
		engine.Reset();
		if (apartment)
			GetApi().RoUninitialize();
	}
};
}

bool OcrAvailable()
{
	OcrLanguages();
	std::lock_guard<std::mutex> lock(g_lang_lock);
	return g_ocr_available;
}

std::vector<std::wstring> OcrLanguages(bool refresh)
{
	{
		std::lock_guard<std::mutex> lock(g_lang_lock);
		if (g_langs_known && !refresh)
			return g_langs;
	}
	QueryLanguages();
	std::lock_guard<std::mutex> lock(g_lang_lock);
	return g_langs;
}

bool OcrHasLanguage(const wchar_t *tag)
{
	return !ResolveTag(tag).empty();
}

bool OcrRecognize(const uint8 *bgra, int w, int h, const wchar_t *tag, std::vector<OcrLine> &out, std::wstring &error)
{
	out.clear();
	if (!GetApi().ok || !OcrAvailable())
	{
		error = L"Windows OCR is not available on this version of Windows";
		return false;
	}
	const std::wstring use = ResolveTag(tag);
	if (use.empty())
	{
		error = L"Windows OCR for this language is not installed";
		return false;
	}

	thread_local ThreadOcr t;
	if (!t.apartment)
	{
		HRESULT hr = GetApi().RoInitialize(RO_INIT_MULTITHREADED);
		t.apartment = SUCCEEDED(hr);
		if (FAILED(hr) && hr != RPC_E_CHANGED_MODE)
		{
			error = L"Windows OCR could not start";
			return false;
		}
	}

	Ptr<WO::IOcrEngineStatics> statics;
	if (FAILED(Factory(L"Windows.Media.Ocr.OcrEngine", statics)) || !statics)
	{
		error = L"Windows OCR could not start";
		return false;
	}
	if (!t.engine || t.tag != use)
	{
		Ptr<WG::ILanguageFactory> lf;
		Ptr<WG::ILanguage> lang;
		HStr htag(use.c_str());
		if (FAILED(Factory(L"Windows.Globalization.Language", lf)) || !lf ||
		    FAILED(lf->CreateLanguage(htag.Get(), lang.Out())) || !lang ||
		    FAILED(statics->TryCreateFromLanguage(lang.Get(), t.engine.Out())) || !t.engine)
		{
			error = L"Windows OCR could not load the language";
			return false;
		}
		t.tag = use;
	}

	UINT32 max_dim = 0;
	statics->get_MaxImageDimension(&max_dim);
	if (max_dim && ((UINT32)w > max_dim || (UINT32)h > max_dim))
	{
		error = L"picture too large for Windows OCR";
		return false;
	}

	Ptr<ABI::Windows::Security::Cryptography::ICryptographicBufferStatics> cb;
	Ptr<ABI::Windows::Storage::Streams::IBuffer> buffer;
	Ptr<WI::ISoftwareBitmapStatics> sbs;
	Ptr<WI::ISoftwareBitmap> bitmap;
	Ptr<__FIAsyncOperation_1_Windows__CMedia__COcr__COcrResult> op;
	Ptr<WF::IAsyncInfo> info;
	if (FAILED(Factory(L"Windows.Security.Cryptography.CryptographicBuffer", cb)) || !cb ||
	    FAILED(cb->CreateFromByteArray((UINT32)(w * h * 4), (BYTE *)bgra, buffer.Out())) || !buffer ||
	    FAILED(Factory(L"Windows.Graphics.Imaging.SoftwareBitmap", sbs)) || !sbs ||
	    FAILED(sbs->CreateCopyFromBuffer(buffer.Get(), WI::BitmapPixelFormat_Bgra8, w, h, bitmap.Out())) || !bitmap ||
	    FAILED(t.engine->RecognizeAsync(bitmap.Get(), op.Out())) || !op ||
	    FAILED(op->QueryInterface(__uuidof(WF::IAsyncInfo), (void **)info.Out())) || !info)
	{
		error = L"Windows OCR failed";
		return false;
	}

	// Free-threaded: polling needs no message pump.
	WF::AsyncStatus status = WF::AsyncStatus::Started;
	for (int i = 0; i < 30000 && status == WF::AsyncStatus::Started; i++)
	{
		if (FAILED(info->get_Status(&status)))
			break;
		if (status == WF::AsyncStatus::Started)
			Sleep(1);
	}
	if (status != WF::AsyncStatus::Completed)
	{
		info->Cancel();
		error = L"Windows OCR did not finish";
		return false;
	}

	Ptr<WO::IOcrResult> result;
	Ptr<__FIVectorView_1_Windows__CMedia__COcr__COcrLine> lines;
	if (FAILED(op->GetResults(result.Out())) || !result || FAILED(result->get_Lines(lines.Out())) || !lines)
	{
		error = L"Windows OCR failed";
		return false;
	}
	UINT32 n = 0;
	lines->get_Size(&n);
	for (UINT32 i = 0; i < n; i++)
	{
		Ptr<WO::IOcrLine> line;
		Ptr<__FIVectorView_1_Windows__CMedia__COcr__COcrWord> words;
		if (FAILED(lines->GetAt(i, line.Out())) || !line || FAILED(line->get_Words(words.Out())) || !words)
			continue;
		OcrLine ol;
		UINT32 nw = 0;
		words->get_Size(&nw);
		for (UINT32 k = 0; k < nw; k++)
		{
			Ptr<WO::IOcrWord> word;
			WF::Rect r;
			HSTRING text = NULL;
			if (FAILED(words->GetAt(k, word.Out())) || !word || FAILED(word->get_BoundingRect(&r)))
				continue;
			word->get_Text(&text);
			S9xTr::Rect wr;
			wr.x = (int)floorf(r.X);
			wr.y = (int)floorf(r.Y);
			wr.w = (int)ceilf(r.X + r.Width) - wr.x;
			wr.h = (int)ceilf(r.Y + r.Height) - wr.y;
			ol.words.push_back(wr);
			ol.word_text.push_back(ToUtf8(TakeHString(text)));
		}
		HSTRING ltext = NULL;
		line->get_Text(&ltext);
		ol.text = ToUtf8(TakeHString(ltext));
		for (const S9xTr::Rect &wr : ol.words)
			ol.box = ol.box.Union(wr);
		if (!ol.words.empty())
			out.push_back(std::move(ol));
	}
	return true;
}

HANDLE OcrInstallLanguage(HWND parent, const wchar_t *tag)
{
	// Capability names carry a region; one per language is enough to read it.
	static const wchar_t *const regions[][2] = {
		{ L"ja", L"ja-JP" }, { L"en", L"en-US" }, { L"zh-Hans", L"zh-CN" }, { L"zh-Hant", L"zh-TW" },
		{ L"ko", L"ko-KR" }, { L"fr", L"fr-FR" }, { L"de", L"de-DE" }, { L"es", L"es-ES" },
		{ L"it", L"it-IT" }, { L"pt", L"pt-BR" }, { L"ru", L"ru-RU" }, { L"sr-Latn", L"sr-Latn-RS" },
		{ L"pl", L"pl-PL" }, { L"cs", L"cs-CZ" }, { L"hu", L"hu-HU" }, { L"ro", L"ro-RO" },
		{ L"nl", L"nl-NL" }, { L"da", L"da-DK" }, { L"nb", L"nb-NO" }, { L"sv", L"sv-SE" },
		{ L"fi", L"fi-FI" }, { L"el", L"el-GR" }, { L"tr", L"tr-TR" }, { L"ar", L"ar-SA" },
	};
	const wchar_t *region = NULL;
	for (auto &r : regions)
		if (tag && !_wcsicmp(r[0], tag))
			region = r[1];
	if (!region)
		return NULL;

	std::wstring params = L"-NoProfile -ExecutionPolicy Bypass -Command \"Write-Host 'Installing Windows OCR (";
	params += region;
	params += L")...'; Get-WindowsCapability -Online | Where-Object { $_.Name -like 'Language.OCR*";
	params += region;
	params += L"*' } | Add-WindowsCapability -Online | Out-Null; Write-Host 'Done.'; Start-Sleep -Seconds 2\"";

	SHELLEXECUTEINFOW sei = { sizeof(sei) };
	sei.fMask = SEE_MASK_NOCLOSEPROCESS;
	sei.hwnd = parent;
	sei.lpVerb = L"runas";
	sei.lpFile = L"powershell.exe";
	sei.lpParameters = params.c_str();
	sei.nShow = SW_SHOWNORMAL;
	if (!ShellExecuteExW(&sei))
		return NULL;
	return sei.hProcess;
}

}
