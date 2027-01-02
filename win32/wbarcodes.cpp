#include "wbarcodes.h"
#include "win32_webcam.h"
#include "wlocale.h"
#include "rsrc/resource.h"
#include "win32_display.h"

#include "../snes9x.h"
#include "../display.h"
#include "../barcodebattler.h"

#define JXL_STATIC_DEFINE
#include <jxl/decode.h>

#include <commdlg.h>
#include <commctrl.h>
#include <shellapi.h>
#include <wincodec.h>
#include <tchar.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <string>
#include <vector>

#pragma comment(lib, "windowscodecs.lib")

extern HINSTANCE g_hInst;

namespace {

const UINT_PTR kCameraTimer = 1;

// The reader the dialog is open for; its cards, code lengths and photos.
S9xBarcodeReader           g_reader = S9X_BARCODE_BATTLER;

HWND                       g_dlg = nullptr;
bool                       g_cameraOn = false;
std::vector<unsigned char> g_frame;
int                        g_frameW = 0;
int                        g_frameH = 0;

// The shown card's photos from the reader's folder in barcodes\ beside the executable.
struct Photo { std::vector<unsigned char> bgrx; int w = 0, h = 0; };
std::wstring               g_photoDir;
const S9xBarcodeReaderCard *g_photoCard = nullptr;
std::vector<Photo>         g_photos;
// Refilling the tree drops its selection; that isn't the user picking nothing.
bool                       g_filling = false;
// The whole code typed in: drawn in the preview when it has no photos.
std::string                g_code;

std::wstring Wide(const char *utf8)
{
	const int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
	std::wstring w(n > 0 ? n - 1 : 0, L'\0');
	if (n > 1)
		MultiByteToWideChar(CP_UTF8, 0, utf8, -1, &w[0], n);
	return w;
}

std::wstring Lower(std::wstring s)
{
	if (!s.empty())
		CharLowerBuffW(&s[0], (DWORD)s.size());
	return s;
}

std::wstring Printf(const wchar_t *format, ...)
{
	wchar_t text[512];
	va_list args;
	va_start(args, format);
	_vsnwprintf(text, 511, format, args);
	va_end(args);
	text[511] = 0;
	return text;
}

// The title bar's reader name; literal per reader so each one is translated.
const wchar_t *ReaderTitle(bool connected)
{
	switch (g_reader)
	{
		case S9X_BARCODE_BARCODEBOY:
			return connected ? _L(L"Barcode Boy (Connected)") : _L(L"Barcode Boy");
		case S9X_BARCODE_BARDIGUN:
			return connected ? _L(L"Barcode Taisen Bardigun (Connected)") : _L(L"Barcode Taisen Bardigun");
		default:
			return connected ? _L(L"Barcode Battler II (Connected)") : _L(L"Barcode Battler II");
	}
}

std::string DigitsOf(HWND hDlg)
{
	char text[64] = "";
	GetDlgItemTextA(hDlg, IDC_BARCODE_EDIT, text, sizeof(text));
	std::string digits;
	for (const char *p = text; *p; p++)
		if (*p != ' ' && *p != '-')
			digits += *p;
	return digits;
}

// Any picture WIC can open, converted to the given pixel format.
bool LoadPixels(const wchar_t *path, REFWICPixelFormatGUID format, int bytesPerPixel,
                std::vector<unsigned char> &pixels, int &w, int &h)
{
	const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
	bool ok = false;

	IWICImagingFactory *factory = nullptr;
	IWICBitmapDecoder *decoder = nullptr;
	IWICBitmapFrameDecode *frame = nullptr;
	IWICFormatConverter *converter = nullptr;

	if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
	                               IID_PPV_ARGS(&factory))) &&
	    SUCCEEDED(factory->CreateDecoderFromFilename(path, nullptr, GENERIC_READ,
	                                                 WICDecodeMetadataCacheOnDemand, &decoder)) &&
	    SUCCEEDED(decoder->GetFrame(0, &frame)) &&
	    SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
	    SUCCEEDED(converter->Initialize(frame, format, WICBitmapDitherTypeNone,
	                                    nullptr, 0.0, WICBitmapPaletteTypeCustom)))
	{
		UINT uw = 0, uh = 0;
		converter->GetSize(&uw, &uh);
		if (uw && uh)
		{
			w = (int)uw;
			h = (int)uh;
			pixels.resize((size_t)uw * uh * bytesPerPixel);
			ok = SUCCEEDED(converter->CopyPixels(nullptr, uw * bytesPerPixel, (UINT)pixels.size(), pixels.data()));
		}
	}

	if (converter) converter->Release();
	if (frame) frame->Release();
	if (decoder) decoder->Release();
	if (factory) factory->Release();
	if (SUCCEEDED(init))
		CoUninitialize();
	return ok;
}

// A JPEG XL picture as top-down 32-bit BGRX, the layout StretchDIBits draws.
bool LoadJxl(const std::wstring &path, Photo &photo)
{
	FILE *f = _wfopen(path.c_str(), L"rb");
	if (!f)
		return false;
	std::vector<unsigned char> data;
	unsigned char chunk[65536];
	for (size_t n; (n = fread(chunk, 1, sizeof(chunk), f)) > 0; )
		data.insert(data.end(), chunk, chunk + n);
	fclose(f);

	JxlDecoder *dec = JxlDecoderCreate(nullptr);
	const JxlPixelFormat format = { 4, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0 };
	bool ok = false;
	if (dec && JxlDecoderSubscribeEvents(dec, JXL_DEC_BASIC_INFO | JXL_DEC_FULL_IMAGE) == JXL_DEC_SUCCESS &&
	    JxlDecoderSetInput(dec, data.data(), data.size()) == JXL_DEC_SUCCESS)
	{
		JxlDecoderCloseInput(dec);
		for (;;)
		{
			const JxlDecoderStatus status = JxlDecoderProcessInput(dec);
			if (status == JXL_DEC_BASIC_INFO)
			{
				JxlBasicInfo info;
				if (JxlDecoderGetBasicInfo(dec, &info) != JXL_DEC_SUCCESS)
					break;
				photo.w = (int)info.xsize;
				photo.h = (int)info.ysize;
			}
			else if (status == JXL_DEC_NEED_IMAGE_OUT_BUFFER)
			{
				size_t size = 0;
				if (JxlDecoderImageOutBufferSize(dec, &format, &size) != JXL_DEC_SUCCESS || size != (size_t)photo.w * photo.h * 4)
					break;
				photo.bgrx.resize(size);
				if (JxlDecoderSetImageOutBuffer(dec, &format, photo.bgrx.data(), size) != JXL_DEC_SUCCESS)
					break;
			}
			else if (status != JXL_DEC_FULL_IMAGE)
			{
				ok = status == JXL_DEC_SUCCESS && !photo.bgrx.empty();
				break;
			}
		}
	}
	JxlDecoderDestroy(dec);

	for (size_t i = 0; ok && i < photo.bgrx.size(); i += 4)
		std::swap(photo.bgrx[i], photo.bgrx[i + 2]);	// RGBA to BGRA
	return ok;
}

// The reader's photo folder in the barcodes folder beside the executable, or
// "" when there is none.
std::wstring PhotoDir()
{
	wchar_t exe[MAX_PATH] = L"";
	std::wstring dir(exe, GetModuleFileNameW(nullptr, exe, MAX_PATH));
	dir.erase(dir.find_last_of(L"\\/") + 1);
	dir += L"barcodes\\" + Wide(S9xBarcodeReaderPhotoFolder(g_reader)) + L"\\";
	const DWORD attr = GetFileAttributesW(dir.c_str());
	return (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) ? dir : std::wstring();
}

// Puts a card's photos in the preview; none for nullptr.
void ShowCard(HWND hDlg, const S9xBarcodeReaderCard *card)
{
	if (card == g_photoCard)
		return;

	g_photoCard = card;
	g_photos.clear();
	if (card && *card->image && !g_photoDir.empty())
		for (const char * const *side = S9xBarcodeReaderPhotoSides(g_reader); *side; side++)
		{
			std::wstring path = g_photoDir + Wide(card->image) + Wide(*side);
			std::replace(path.begin(), path.end(), L'/', L'\\');
			Photo photo;
			if (LoadJxl(path, photo))
				g_photos.push_back(std::move(photo));
		}

	InvalidateRect(GetDlgItem(hDlg, IDC_BARCODE_PREVIEW), nullptr, TRUE);
}

void CodeEdited(HWND hDlg)
{
	const std::string digits = DigitsOf(hDlg);
	const int n = (int)digits.size();
	const bool allDigits = digits.find_first_not_of("0123456789") == std::string::npos;
	const bool lengthOk = allDigits && S9xBarcodeReaderTakes(g_reader, n);
	const S9xBarcodeReaderCard *card = lengthOk ? S9xBarcodeReaderCardFind(g_reader, digits.c_str()) : nullptr;

	std::wstring status;
	if (n == 0)
		;
	else if (!allDigits)
		status = _L(L"A barcode holds only digits.");
	else if (!lengthOk)
		status = Printf(g_reader == S9X_BARCODE_BATTLER    ? _L(L"%d digits; a barcode has 8, 12 or 13.")
		              : g_reader == S9X_BARCODE_BARCODEBOY ? _L(L"%d digits; a Barcode Boy card has 13.")
		                                                   : _L(L"%d digits; a barcode has 13, or 8 for EAN-8."), n);
	else if (!S9xBarcodeChecksumValid(digits.c_str()))
		status = _L(L"The check digit doesn't add up. A printed barcode would not read like this, but it can still be sent.");
	else if (card)
		status = Printf(_L(L"%ls, from %ls."), (Wide(card->name) + (*card->kana ? L"  " + Wide(card->kana) : L"")).c_str(),
		                Wide(card->branch).c_str());
	else if (n == 8 && g_reader == S9X_BARCODE_BARDIGUN)
		status = _L(L"Valid EAN-8 barcode. It reads, but it is too weak to hatch an egg.");
	else
		status = Printf(_L(L"Valid %s barcode."), n == 13 ? L"EAN-13" : n == 12 ? L"UPC-A" : L"EAN-8");

	SetDlgItemTextW(hDlg, IDC_BARCODE_STATUS, status.c_str());
	EnableWindow(GetDlgItem(hDlg, IDOK), lengthOk && S9xBarcodeReaderConnected());
	ShowCard(hDlg, card);

	const std::string code = lengthOk ? digits : std::string();
	if (code != g_code)
	{
		g_code = code;
		InvalidateRect(GetDlgItem(hDlg, IDC_BARCODE_PREVIEW), nullptr, TRUE);
	}
}

// Scan needs Input > Barcodes > Connect on; the title says when it is.
void ShowConnected(HWND hDlg)
{
	const bool on = S9xBarcodeReaderConnected();
	SetWindowTextW(hDlg, ReaderTitle(on));
	SetDlgItemTextW(hDlg, IDC_BARCODE_CONNECT_NOTE, on ? L"" : _L(L"Connect first: Input > Barcodes > Connect."));
	CodeEdited(hDlg);
}

void Found(HWND hDlg, const char *code, const TCHAR *where)
{
	SetDlgItemTextA(hDlg, IDC_BARCODE_EDIT, code);
	TCHAR status[128];
	_sntprintf(status, 127, _L(TEXT("Read %hs from the %s.")), code, where);
	status[127] = 0;
	SetDlgItemText(hDlg, IDC_BARCODE_STATUS, status);
}

void ReadImage(HWND hDlg, const TCHAR *file)
{
	std::vector<unsigned char> luma;
	int w = 0, h = 0;
	if (!LoadPixels(file, GUID_WICPixelFormat8bppGray, 1, luma, w, h))
	{
		MessageBoxW(hDlg, _L(L"This picture could not be opened."), ReaderTitle(false), MB_OK | MB_ICONWARNING);
		return;
	}

	char code[14];
	if (S9xBarcodeDecode(luma.data(), w, h, w, code))
		Found(hDlg, code, _L(TEXT("picture")));
	else
		MessageBoxW(hDlg, _L(L"No EAN-13, UPC-A or EAN-8 barcode was found in this picture. Crop it closer to the barcode and keep the bars upright."),
		            ReaderTitle(false), MB_OK | MB_ICONINFORMATION);
}

void FromImage(HWND hDlg)
{
	TCHAR file[MAX_PATH] = TEXT("");
	OPENFILENAME ofn = {};
	ofn.lStructSize = sizeof(ofn);
	ofn.hwndOwner = hDlg;
	ofn.lpstrFilter = TEXT("Images (*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff\0All Files (*.*)\0*.*\0\0");
	ofn.lpstrFile = file;
	ofn.nMaxFile = MAX_PATH;
	ofn.lpstrTitle = TEXT("Read Barcode from Image");
	ofn.Flags = OFN_HIDEREADONLY | OFN_FILEMUSTEXIST;
	if (GetOpenFileName(&ofn))
		ReadImage(hDlg, file);
}

// A picture dropped anywhere on the dialog reads like one picked with From Image.
void DroppedImage(HWND hDlg, HDROP drop)
{
	TCHAR file[MAX_PATH] = TEXT("");
	const bool got = DragQueryFile(drop, 0, file, MAX_PATH) > 0;
	DragFinish(drop);
	if (got)
		ReadImage(hDlg, file);
}

// One printed card: the run of entries from i sharing its branch and photos
// (a card with several barcodes); a single entry when it has no photos.
int CardEnd(const S9xBarcodeReaderCard *cards, int count, int i)
{
	int j = i + 1;
	if (*cards[i].image)
		while (j < count && !strcmp(cards[j].branch, cards[i].branch) && !strcmp(cards[j].image, cards[i].image))
			j++;
	return j;
}

bool CardMatches(const S9xBarcodeReaderCard &card, const std::wstring &find)
{
	return find.empty() || Lower(Wide(card.name)).find(find) != std::wstring::npos ||
	       Wide(card.kana).find(find) != std::wstring::npos ||
	       Lower(Wide(card.branch)).find(find) != std::wstring::npos || Wide(card.code).find(find) != std::wstring::npos ||
	       (card.group && Lower(Wide(card.group)).find(find) != std::wstring::npos);
}

// A card with several barcodes is named after them, less their positions.
std::wstring CardLabel(const S9xBarcodeReaderCard *cards, int i, int end)
{
	std::vector<std::wstring> names;
	for (int k = i; k < end; k++)
	{
		std::wstring name = Wide(cards[k].name);
		for (const wchar_t *where : { L" (Up)", L" (Down)", L" (Left)", L" (Right)", L" (Front)", L" (Back)" })
		{
			const size_t n = wcslen(where);
			if (name.size() > n && !name.compare(name.size() - n, n, where))
			{
				name.erase(name.size() - n);
				break;
			}
		}
		if (std::find(names.begin(), names.end(), name) == names.end())
			names.push_back(name);
	}

	std::wstring label;
	for (const std::wstring &name : names)
		label += (label.empty() ? L"" : L" / ") + name;
	return label;
}

// The reader's known cards with a branch, group, name or code holding the
// search text: one branch per card set or game, per group within it and per
// card with several barcodes. With nothing to search for, only the loaded
// game's branch is open.
void FillCards(HWND hDlg)
{
	HWND tree = GetDlgItem(hDlg, IDC_BARCODE_CARDS);
	wchar_t text[64] = L"";
	GetDlgItemTextW(hDlg, IDC_BARCODE_SEARCH, text, 64);
	const std::wstring find = Lower(text);
	const char *open = S9xBarcodeReaderOpenBranch(g_reader);

	SendMessage(tree, WM_SETREDRAW, FALSE, 0);
	g_filling = true;
	TreeView_DeleteAllItems(tree);

	int count = 0;
	const S9xBarcodeReaderCard *cards = S9xBarcodeReaderCards(g_reader, &count);
	const char *branchName = nullptr, *group = nullptr;
	HTREEITEM branch = nullptr, groupItem = nullptr;
	int inBranch = 0, inGroup = 0;

	auto setCountLabel = [&](HTREEITEM hItem, const char *name, int n) {
		std::wstring label = Wide(name) + L" (" + std::to_wstring(n) + L")";
		TVITEMW item = {};
		item.mask = TVIF_TEXT;
		item.hItem = hItem;
		item.pszText = &label[0];
		SendMessage(tree, TVM_SETITEMW, 0, (LPARAM)&item);
	};
	auto closeGroup = [&]() {
		if (!groupItem)
			return;
		setCountLabel(groupItem, group, inGroup);
		TreeView_Expand(tree, groupItem, TVE_EXPAND);
		groupItem = nullptr;
	};
	auto closeBranch = [&]() {
		closeGroup();
		if (!branch)
			return;
		setCountLabel(branch, branchName, inBranch);
		if (!find.empty() || (open && !strcmp(open, branchName)))
			TreeView_Expand(tree, branch, TVE_EXPAND);
	};

	for (int i = 0, end; i < count; i = end)
	{
		end = CardEnd(cards, count, i);
		bool hit = false;
		for (int k = i; k < end && !hit; k++)
			hit = CardMatches(cards[k], find);
		if (!hit)
			continue;

		TVINSERTSTRUCTW ins = {};
		ins.hInsertAfter = TVI_LAST;
		ins.item.mask = TVIF_TEXT | TVIF_PARAM;

		if (!branchName || strcmp(branchName, cards[i].branch))
		{
			closeBranch();
			branchName = cards[i].branch;
			inBranch = 0;
			std::wstring label = Wide(branchName);
			ins.hParent = TVI_ROOT;
			ins.item.pszText = &label[0];
			ins.item.lParam = -1;
			branch = (HTREEITEM)SendMessage(tree, TVM_INSERTITEMW, 0, (LPARAM)&ins);
		}

		// lParam: the entry for a barcode, -2 - first entry for a card's branch
		HTREEITEM under = branch;
		if (cards[i].group)
		{
			if (!groupItem || strcmp(group, cards[i].group))
			{
				closeGroup();
				group = cards[i].group;
				inGroup = 0;
				std::wstring label = Wide(group);
				ins.hParent = branch;
				ins.item.pszText = &label[0];
				ins.item.lParam = -1;
				groupItem = (HTREEITEM)SendMessage(tree, TVM_INSERTITEMW, 0, (LPARAM)&ins);
			}
			under = groupItem;
			inGroup++;
		}
		else
			closeGroup();

		HTREEITEM parent = under;
		if (end - i > 1)
		{
			std::wstring label = CardLabel(cards, i, end);
			ins.hParent = under;
			ins.item.pszText = &label[0];
			ins.item.lParam = -2 - i;
			parent = (HTREEITEM)SendMessage(tree, TVM_INSERTITEMW, 0, (LPARAM)&ins);
		}

		for (int k = i; k < end; k++)
		{
			std::wstring label = Wide(cards[k].name) + L"  " + Wide(cards[k].code);
			ins.hParent = parent;
			ins.item.pszText = &label[0];
			ins.item.lParam = k;
			SendMessage(tree, TVM_INSERTITEMW, 0, (LPARAM)&ins);
		}

		if (parent != under && !find.empty())
			TreeView_Expand(tree, parent, TVE_EXPAND);
		inBranch++;
	}
	closeBranch();
	g_filling = false;

	SendMessage(tree, WM_SETREDRAW, TRUE, 0);
	InvalidateRect(tree, nullptr, TRUE);
}

// The entry under a tree item: a barcode, or with branch set the first
// barcode of a card's branch; nullptr otherwise.
const S9xBarcodeReaderCard *CardOf(HWND tree, HTREEITEM hItem, bool branch = false)
{
	TVITEMW item = {};
	item.mask = TVIF_PARAM;
	item.hItem = hItem;
	if (!hItem || !SendMessage(tree, TVM_GETITEMW, 0, (LPARAM)&item))
		return nullptr;

	int count = 0;
	const S9xBarcodeReaderCard *cards = S9xBarcodeReaderCards(g_reader, &count);
	const LPARAM entry = branch ? -2 - item.lParam : item.lParam;
	return entry >= 0 && entry < count ? &cards[entry] : nullptr;
}

void StopCamera(HWND hDlg)
{
	if (!g_cameraOn)
		return;

	g_cameraOn = false;
	KillTimer(hDlg, kCameraTimer);
	SetDlgItemText(hDlg, IDC_BARCODE_CAMERA_TOGGLE, _L(TEXT("Start &Camera")));
	g_frame.clear();
	InvalidateRect(GetDlgItem(hDlg, IDC_BARCODE_PREVIEW), nullptr, TRUE);
}

// The camera Video > Display Configuration has on, or why there is none to
// start. That dialog is the only place a camera is picked.
void ShowCameraChoice(HWND hDlg)
{
	std::vector<std::wstring> names;
	GBCameraEnumerate(names);
	const bool ready = Settings.GBVideoCamera && Settings.GBVideoCameraIndex < names.size();
	SetDlgItemTextW(hDlg, IDC_BARCODE_CAMERA,
	                ready           ? names[Settings.GBVideoCameraIndex].c_str()
	                : names.empty() ? _L(L"No video camera found.")
	                                : _L(L"Turn on Enable Video Camera and pick a camera in Video\u00A0>\u00A0Display Configuration."));
	EnableWindow(GetDlgItem(hDlg, IDC_BARCODE_CAMERA_TOGGLE), ready);
	if (!ready)
		StopCamera(hDlg);
}

// Reads the camera Display Configuration runs; it starts it only if that failed.
void ToggleCamera(HWND hDlg)
{
	if (g_cameraOn)
	{
		StopCamera(hDlg);
		return;
	}

	if (!GBCameraIsRunning() && !GBCameraStart(Settings.GBVideoCameraIndex))
	{
		SetDlgItemText(hDlg, IDC_BARCODE_STATUS, _L(TEXT("The camera could not be started.")));
		return;
	}

	g_cameraOn = true;
	SetDlgItemText(hDlg, IDC_BARCODE_CAMERA_TOGGLE, _L(TEXT("Stop &Camera")));
	SetTimer(hDlg, kCameraTimer, 100, nullptr);
}

void PollCamera(HWND hDlg)
{
	if (!GBCameraGetFrame(g_frame, g_frameW, g_frameH))
		return;

	InvalidateRect(GetDlgItem(hDlg, IDC_BARCODE_PREVIEW), nullptr, FALSE);

	char code[14];
	if (S9xBarcodeDecode(g_frame.data(), g_frameW, g_frameH, g_frameW, code) && DigitsOf(hDlg) != code)
	{
		Found(hDlg, code, _L(TEXT("camera")));
		MessageBeep(MB_OK);
	}
}

// The shown card's photos side by side, each fitted to an equal share of the box.
void DrawPhotos(const DRAWITEMSTRUCT *dis)
{
	const RECT &rc = dis->rcItem;
	const int n = (int)g_photos.size(), gap = 6;
	const int slotW = (rc.right - rc.left - gap * (n + 1)) / n, slotH = rc.bottom - rc.top - gap * 2;

	SetStretchBltMode(dis->hDC, HALFTONE);
	for (int i = 0; i < n; i++)
	{
		const Photo &p = g_photos[i];
		int w = slotW, h = slotW * p.h / p.w;
		if (h > slotH)
		{
			h = slotH;
			w = slotH * p.w / p.h;
		}
		const int x = rc.left + gap + i * (slotW + gap) + (slotW - w) / 2;
		const int y = rc.top + (rc.bottom - rc.top - h) / 2;

		BITMAPINFOHEADER bi = { sizeof(bi), p.w, -p.h, 1, 32, BI_RGB };	// top-down
		StretchDIBits(dis->hDC, x, y, w, h, 0, 0, p.w, p.h, p.bgrx.data(), (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY);
	}
}

// A code with no photos as its printed barcode: bars on a white label, the
// guard bars running down between the digits.
bool DrawBarcode(const DRAWITEMSTRUCT *dis)
{
	bool bars[95];
	const int modules = S9xBarcodeReaderBars(g_code.c_str(), bars);
	if (!modules)
		return false;

	// A UPC-A prints as the EAN-13 it reads as.
	const std::string code = g_code.size() == 12 ? "0" + g_code : g_code;
	const bool ean13 = modules == 95;
	const int quietL = ean13 ? 11 : 7, quietR = 7, total = quietL + modules + quietR;
	const RECT &rc = dis->rcItem;
	const int boxW = rc.right - rc.left, boxH = rc.bottom - rc.top;
	const int m = boxW * 85 / 100 / total > 1 ? boxW * 85 / 100 / total : 1;	// pixels per module
	const int digitH = 9 * m, pad = 4 * m;
	const int barH = 55 * m < boxH - digitH - 2 * pad - 8 ? 55 * m : boxH - digitH - 2 * pad - 8;
	const int w = total * m, h = pad + barH + digitH + pad;
	const int x0 = rc.left + (boxW - w) / 2, y0 = rc.top + (boxH - h) / 2;
	const int barsX = x0 + quietL * m, barTop = y0 + pad;

	RECT label = { x0, y0, x0 + w, y0 + h };
	FillRect(dis->hDC, &label, (HBRUSH)GetStockObject(WHITE_BRUSH));

	const int half = ean13 ? 6 : 4, mid = 3 + 7 * half;
	for (int i = 0; i < modules; i++)
	{
		if (!bars[i])
			continue;
		const bool guard = i < 3 || i >= modules - 3 || (i >= mid && i < mid + 5);
		RECT bar = { barsX + i * m, barTop, barsX + (i + 1) * m, barTop + barH + (guard ? digitH / 2 : 0) };
		FillRect(dis->hDC, &bar, (HBRUSH)GetStockObject(BLACK_BRUSH));
	}

	HFONT font = CreateFontW(-digitH, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
	                         CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
	HGDIOBJ old = SelectObject(dis->hDC, font);
	SetBkMode(dis->hDC, TRANSPARENT);
	SetTextColor(dis->hDC, RGB(0, 0, 0));

	// Each digit under its own seven modules; an EAN-13's first one in the quiet zone.
	auto digit = [&](char c, int left) {
		RECT r = { left, barTop + barH, left + 7 * m, barTop + barH + digitH + m };
		DrawTextA(dis->hDC, &c, 1, &r, DT_CENTER | DT_TOP | DT_SINGLELINE | DT_NOCLIP);
	};
	int k = 0;
	if (ean13)
		digit(code[k++], barsX - 9 * m);
	for (int i = 0; i < half; i++)
		digit(code[k++], barsX + (3 + 7 * i) * m);
	for (int i = 0; i < half; i++)
		digit(code[k++], barsX + (mid + 5 + 7 * i) * m);

	SelectObject(dis->hDC, old);
	DeleteObject(font);
	return true;
}

void PaintPreview(const DRAWITEMSTRUCT *dis)
{
	const RECT &rc = dis->rcItem;
	FillRect(dis->hDC, &rc, GetSysColorBrush(COLOR_BTNFACE));

	if (!g_cameraOn && !g_photos.empty())
	{
		DrawPhotos(dis);
		return;
	}
	if (!g_cameraOn && DrawBarcode(dis))
		return;

	if (g_frame.empty() || g_frameW <= 0 || g_frameH <= 0)
	{
		RECT text = rc;
		InflateRect(&text, -8, -8);
		SetBkMode(dis->hDC, TRANSPARENT);
		SelectObject(dis->hDC, (HFONT)SendMessage(dis->hwndItem, WM_GETFONT, 0, 0));
		DrawText(dis->hDC, g_cameraOn ? _L(TEXT("Waiting for the camera..."))
		                              : _L(TEXT("Hold the barcode up to the camera, straight and in focus.")),
		         -1, &text, DT_CENTER | DT_WORDBREAK);
		return;
	}

	struct { BITMAPINFOHEADER h; RGBQUAD pal[256]; } bmi = {};
	bmi.h.biSize = sizeof(bmi.h);
	bmi.h.biWidth = g_frameW;
	bmi.h.biHeight = -g_frameH;	// top-down
	bmi.h.biPlanes = 1;
	bmi.h.biBitCount = 8;
	bmi.h.biCompression = BI_RGB;
	bmi.h.biClrUsed = 256;
	for (int i = 0; i < 256; i++)
		bmi.pal[i].rgbRed = bmi.pal[i].rgbGreen = bmi.pal[i].rgbBlue = (BYTE)i;

	// DIB rows are DWORD aligned; widths that aren't need a padded copy.
	const int stride = (g_frameW + 3) & ~3;
	std::vector<unsigned char> padded;
	const unsigned char *bits = g_frame.data();
	if (stride != g_frameW)
	{
		padded.resize((size_t)stride * g_frameH);
		for (int y = 0; y < g_frameH; y++)
			memcpy(&padded[(size_t)y * stride], &g_frame[(size_t)y * g_frameW], g_frameW);
		bits = padded.data();
	}

	const int boxW = rc.right - rc.left, boxH = rc.bottom - rc.top;
	int w = boxW, h = boxW * g_frameH / g_frameW;
	if (h > boxH)
	{
		h = boxH;
		w = boxH * g_frameW / g_frameH;
	}
	const int x = rc.left + (boxW - w) / 2, y = rc.top + (boxH - h) / 2;

	// Mirrored, as a webcam preview is expected to look; the decoder reads
	// both directions, so it gets the frame as captured.
	SetStretchBltMode(dis->hDC, HALFTONE);
	StretchDIBits(dis->hDC, x + w, y, -w, h, 0, 0, g_frameW, g_frameH, bits,
	              (BITMAPINFO *)&bmi, DIB_RGB_COLORS, SRCCOPY);
}

// Painted off-screen and copied in one go: on screen, every camera frame would
// first flash the background fill.
void DrawPreview(const DRAWITEMSTRUCT *dis)
{
	const RECT &rc = dis->rcItem;
	const int w = rc.right - rc.left, h = rc.bottom - rc.top;
	HDC dc = CreateCompatibleDC(dis->hDC);
	HBITMAP bmp = CreateCompatibleBitmap(dis->hDC, w, h);
	HGDIOBJ old = SelectObject(dc, bmp);

	DRAWITEMSTRUCT off = *dis;
	off.hDC = dc;
	OffsetRect(&off.rcItem, -rc.left, -rc.top);
	PaintPreview(&off);
	BitBlt(dis->hDC, rc.left, rc.top, w, h, dc, 0, 0, SRCCOPY);

	SelectObject(dc, old);
	DeleteObject(bmp);
	DeleteDC(dc);
}

// Any 13 digits work; the Game Boy games' made-up codes carry JAN's old
// flag 49, as most of their cards do.
void RandomCode(char out[14])
{
	S9xBarcodeRandom(out);
	if (g_reader == S9X_BARCODE_BATTLER)
		return;

	out[0] = '4';
	out[1] = '9';
	int sum = 0;
	for (int i = 0; i < 12; i++)
		sum += (out[i] - '0') * ((i & 1) ? 3 : 1);
	out[12] = (char)('0' + (10 - sum % 10) % 10);
}

INT_PTR CALLBACK DlgBarcodes(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		case WM_INITDIALOG:
		{
			LocalizeDialog(hDlg);
			const bool battler = g_reader == S9X_BARCODE_BATTLER;
			SetDlgItemTextW(hDlg, IDC_BARCODE_INTRO,
			                battler ? _L(L"Enter a card's 13-digit (EAN-13), 12-digit (UPC-A) or 8-digit (EAN-8) barcode, pick a known card, or read it with a camera or from a picture.")
			                : g_reader == S9X_BARCODE_BARCODEBOY
			                        ? _L(L"Enter a card's 13-digit (JAN/EAN-13) barcode, pick a known card, or read it with a camera or from a picture.")
			                        : _L(L"Enter a card's 13-digit (JAN/EAN-13) or 8-digit (EAN-8) barcode, pick a known card, or read it with a camera or from a picture. Shop barcodes work too."));
			SetDlgItemTextW(hDlg, IDC_BARCODE_NOTE,
			                battler ? _L(L"Some games look for the Barcode Battler only when they start; reset the game if it doesn't respond.")
			                        : _L(L"The game reads the card the next time it asks for one."));

			g_photoDir = PhotoDir();
			g_photoCard = nullptr;
			g_photos.clear();
			g_code.clear();
			SendDlgItemMessage(hDlg, IDC_BARCODE_EDIT, EM_SETLIMITTEXT, 20, 0);
			SendDlgItemMessage(hDlg, IDC_BARCODE_EDIT, EM_SETCUEBANNER, TRUE, (LPARAM)L"Type your barcode");
			SetDlgItemTextA(hDlg, IDC_BARCODE_EDIT, S9xBarcodeReaderLastCode(g_reader));
			ShowCameraChoice(hDlg);

			ShowConnected(hDlg);	// the title too
			DragAcceptFiles(hDlg, TRUE);
			SendDlgItemMessage(hDlg, IDC_BARCODE_SEARCH, EM_SETCUEBANNER, TRUE,
			                   (LPARAM)(battler ? L"Name, set or barcode" : L"Name, game or barcode"));
			FillCards(hDlg);
			return TRUE;
		}

		case WM_NOTIFY:
		{
			const NMHDR *nm = (const NMHDR *)lParam;
			if (nm->idFrom != IDC_BARCODE_CARDS)
				break;

			// Picking a barcode types its code; a set, game or card's branch
			// clears it, a card's branch still showing its photos; a
			// double-click on a barcode scans it.
			if (nm->code == TVN_SELCHANGEDW && !g_filling)
			{
				const HTREEITEM picked = ((const NMTREEVIEWW *)lParam)->itemNew.hItem;
				if (const S9xBarcodeReaderCard *card = CardOf(nm->hwndFrom, picked))
				{
					SetDlgItemTextA(hDlg, IDC_BARCODE_EDIT, card->code);
					ShowCard(hDlg, card);	// this set's printing, not the first card with the code
				}
				else
				{
					SetDlgItemTextA(hDlg, IDC_BARCODE_EDIT, "");
					ShowCard(hDlg, CardOf(nm->hwndFrom, picked, true));
				}
				return TRUE;
			}
			if (nm->code == NM_DBLCLK && CardOf(nm->hwndFrom, TreeView_GetSelection(nm->hwndFrom)))
			{
				PostMessage(hDlg, WM_COMMAND, IDOK, 0);
				SetWindowLongPtr(hDlg, DWLP_MSGRESULT, TRUE);
				return TRUE;
			}
			break;
		}

		case WM_DROPFILES:
			DroppedImage(hDlg, (HDROP)wParam);
			return TRUE;

		case WM_DRAWITEM:
			if (wParam == IDC_BARCODE_PREVIEW)
			{
				DrawPreview((const DRAWITEMSTRUCT *)lParam);
				return TRUE;
			}
			break;

		case WM_TIMER:
			if (wParam == kCameraTimer)
				PollCamera(hDlg);
			return TRUE;

		case WM_COMMAND:
			switch (LOWORD(wParam))
			{
				case IDC_BARCODE_EDIT:
					if (HIWORD(wParam) == EN_CHANGE)
						CodeEdited(hDlg);
					return TRUE;

				case IDC_BARCODE_SEARCH:
					if (HIWORD(wParam) == EN_CHANGE)
						FillCards(hDlg);
					return TRUE;

				case IDC_BARCODE_RANDOM:
				{
					char code[14];
					RandomCode(code);
					SetDlgItemTextA(hDlg, IDC_BARCODE_EDIT, code);
					return TRUE;
				}

				case IDC_BARCODE_IMAGE:
					FromImage(hDlg);
					return TRUE;

				case IDC_BARCODE_CAMERA_TOGGLE:
					ToggleCamera(hDlg);
					return TRUE;

				// Scans and stays open: the game runs on behind it.
				case IDOK:
				{
					std::wstring refused;
					if (S9xBarcodeReaderFor(!Settings.StopEmulation) != g_reader || !S9xBarcodeReaderGameReads(g_reader))
						refused = g_reader == S9X_BARCODE_BATTLER    ? _L(L"The running game doesn't read the Barcode Battler.")
						        : g_reader == S9X_BARCODE_BARCODEBOY ? _L(L"The running game doesn't read the Barcode Boy.")
						                                             : _L(L"The running game doesn't read the Barcode Taisen Bardigun.");
					else if (const char *busy = S9xBarcodeReaderPortBusy(g_reader))
						refused = std::wstring(ReaderTitle(false)) + L": " + Wide(busy) + L".";
					if (!refused.empty())
					{
						SetDlgItemTextW(hDlg, IDC_BARCODE_STATUS, refused.c_str());
						return TRUE;
					}
					// A double-click on a card asks too, past the greyed button.
					if (!S9xBarcodeReaderConnected() || !S9xBarcodeReaderScan(g_reader, DigitsOf(hDlg).c_str()))
						return TRUE;

					WinBarcodeScanned(g_reader);
					TCHAR status[64];
					_sntprintf(status, 63, _L(TEXT("Scanned %hs.")), S9xBarcodeReaderLastCode(g_reader));
					status[63] = 0;
					SetDlgItemText(hDlg, IDC_BARCODE_STATUS, status);
					return TRUE;
				}

				case IDCANCEL:
					StopCamera(hDlg);
					DestroyWindow(hDlg);
					RestoreSNESDisplay();
					return TRUE;
			}
			break;

		// Modeless: the frame's X button has to close the dialog itself.
		case WM_CLOSE:
			SendMessage(hDlg, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), 0);
			return TRUE;

		// Also reached at app teardown, where the parent takes the dialog down
		// and the camera is stopped on the way out.
		case WM_DESTROY:
			g_cameraOn = false;
			g_dlg = nullptr;
			return TRUE;
	}

	return FALSE;
}

} // namespace

void WinShowBarcodeDialog(HWND parent, S9xBarcodeReader reader)
{
	if (g_dlg && g_reader == reader)
	{
		ShowWindow(g_dlg, SW_RESTORE);
		SetForegroundWindow(g_dlg);
		return;
	}
	WinCloseBarcodeDialog();	// open for another reader's cards

	INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_TREEVIEW_CLASSES };
	InitCommonControlsEx(&icc);

	g_reader = reader;
	RestoreGUIDisplay();
	g_dlg = CreateDialog(g_hInst, MAKEINTRESOURCE(IDD_BARCODES), parent, DlgBarcodes);
	if (g_dlg)
		ShowWindow(g_dlg, SW_SHOW);
	else
		RestoreSNESDisplay();
}

HWND WinBarcodeDialog()
{
	return g_dlg;
}

void WinCloseBarcodeDialog()
{
	if (g_dlg)
		SendMessage(g_dlg, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), 0);
}

void WinBarcodeConnectChanged()
{
	if (g_dlg)
		ShowConnected(g_dlg);
}

void WinBarcodeCameraChanged()
{
	if (g_dlg)
		ShowCameraChoice(g_dlg);
}

void WinBarcodeScanned(S9xBarcodeReader reader)
{
	const char *code = S9xBarcodeReaderLastCode(reader);
	const S9xBarcodeReaderCard *card = S9xBarcodeReaderCardFind(reader, code);
	char msg[160];
	snprintf(msg, sizeof(msg), "%s: %s scanned", S9xBarcodeReaderName(reader), card ? card->name : code);
	S9xSetInfoString(msg);
}
