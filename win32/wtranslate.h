#ifndef WTRANSLATE_H
#define WTRANSLATE_H

#include <windows.h>
#include <tchar.h>

// Video > Translate on win32: settings, the llama.cpp server it downloads to
// <exe dir>\translate, the reader (Windows OCR or a vision model), the
// per-game cache and the GDI text renderer. Watching the frame and painting
// over the original text is translate.cpp's (S9xTr::Overlay).

enum
{
	TR_READER_OCR = 0,            // Windows OCR reads, the model translates
	TR_READER_VISION_BOXES = 1,   // Windows OCR finds the text, the model reads it
	TR_READER_VISION_SCREEN = 2,  // the model finds and reads (no Windows OCR)
	TR_READER_COUNT
};

enum
{
	TR_TRIGGER_AUTO = 0,          // when new text settles on screen
	TR_TRIGGER_HOTKEY = 1         // only on the "Translate Now" hotkey
};

enum
{
	TR_PRESET_OLD_CPU = 0,
	TR_PRESET_FAST_CPU,
	TR_PRESET_WEAK_GPU,
	TR_PRESET_STRONG_GPU,
	TR_PRESET_COUNT,
	TR_PRESET_CUSTOM = -1,
	TR_PRESET_UNSET = -2       // settings never opened: suggest one
};

enum
{
	TR_GPU_LAYERS_AUTO = -1,      // llama.cpp fits what the GPU can hold
	TR_GPU_LAYERS_NONE = 0,
	TR_GPU_LAYERS_ALL = 999
};

struct WinTranslateConfig
{
	bool  Enabled;
	char  Source[16];             // game language code ("" = auto)
	int   Reader;                 // TR_READER_*
	int   Trigger;                // TR_TRIGGER_*
	char  Runtime[16];            // llama.cpp build folder: cpu, vulkan, cuda
	char  Model[48];              // model catalog id
	bool  PauseWhileTranslating;
	int   Threads;                // 0 = auto
	int   GpuLayers;              // TR_GPU_LAYERS_* or a count
	int   VisionDetail;           // picture scale for the vision model, 2..4
	int   ScanIntervalMs;         // least time between two automatic scans
	int   MinTextPx;              // smallest glyph height (game pixels), 0 = auto
	TCHAR Font[64];               // empty = picked by language
	int   Preset;                 // last preset applied, TR_PRESET_CUSTOM after edits
	int   DownloadSource;         // models from: 0 fastest, 1 huggingface.co, 2 hf-mirror.com
	char  Translator[48];         // the model that translates; "" = the reading model
};

extern WinTranslateConfig TranslateCfg;

void WinTranslateInit();          // after the config is loaded
void WinTranslateShutdown();      // stops the worker and the server

// Video > Translate > Enable. Turning on without a runtime or model opens
// the settings instead.
void WinTranslateSetEnabled(bool on);
bool WinTranslateEnabled();
void WinTranslateNow();           // hotkey: scan the current picture
void WinTranslatePeek(bool on);   // Toggle Translation: show the original text
bool WinTranslatePeeking();
void WinTranslateContentChanged();   // a game was loaded
void WinTranslateLanguageChanged();  // File > Language changed the target
void WinTranslateSettingsChanged();  // the settings dialog applied

// Main window messages from the worker (results, pause, status).
#define WM_TRANSLATE_NOTIFY (WM_APP + 0x7A0)
void WinTranslateOnNotify(WPARAM wParam, LPARAM lParam);

// Video > Translate > Settings..., modeless.
void WinShowTranslateDialog(HWND parent);
HWND WinTranslateDialog();        // the open dialog, or NULL

#endif
