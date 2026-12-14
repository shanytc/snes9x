// Video > Translate: what can be downloaded, where it goes, what this
// computer can run, and the presets picked from that.

#include "wtranslate_internal.h"
#include "wtranslate.h"

#include <dxgi.h>
#include <intrin.h>
#include <string.h>

namespace WinTr
{

// llama.cpp v1.1.1 (nightly b12977). Pinned: the server's flags and API move
// between builds; bumping it means checking those and the hashes below.
const char *const kLlamaBuild = "b12977";

#define LLAMA_URL(file) "https://github.com/ggml-org/llama.cpp/releases/download/b12977/" file
#define HF_URL(repo, rev, file) "https://huggingface.co/" repo "/resolve/" rev "/" file

static const RuntimeInfo kRuntimesX64[] = {
	{ "cpu", TEXT("CPU (any computer)"), false,
	  { { LLAMA_URL("llama-b12977-bin-win-cpu-x64.zip"), "llama-b12977-bin-win-cpu-x64.zip", 25598865ull,
	      "1c61e1b217253870cd32b1f8b066c8d9873776b30a3f26720f33468361dd78f8" } }, 1 },
	{ "vulkan", TEXT("Vulkan (NVIDIA, AMD or Intel GPU)"), true,
	  { { LLAMA_URL("llama-b12977-bin-win-vulkan-x64.zip"), "llama-b12977-bin-win-vulkan-x64.zip", 38599391ull,
	      "7eb25d19b6279242eadcd6bca45a1ffb2660b7de7fe074014ae6e2dc739c511f" } }, 1 },
	{ "cuda", TEXT("CUDA 12 (NVIDIA GTX 900 or newer)"), true,
	  { { LLAMA_URL("llama-b12977-bin-win-cuda-12.4-x64.zip"), "llama-b12977-bin-win-cuda-12.4-x64.zip", 375547503ull,
	      "0a95aeee1a1289fb88b982f40885d9a404a5d924d127c8f8b75e6242a24a9591" },
	    { LLAMA_URL("cudart-llama-bin-win-cuda-12.4-x64.zip"), "cudart-llama-bin-win-cuda-12.4-x64.zip", 391443627ull,
	      "8c79a9b226de4b3cacfd1f83d24f962d0773be79f1e7b75c6af4ded7e32ae1d6" } }, 2 },
};

static const RuntimeInfo kRuntimesArm64[] = {
	{ "cpu", TEXT("CPU (any computer)"), false,
	  { { LLAMA_URL("llama-b12977-bin-win-cpu-arm64.zip"), "llama-b12977-bin-win-cpu-arm64.zip", 13533655ull,
	      "623c2062368a14660c16d837c6b9c71e36981f21ed0bb80e226ac631552f0782" } }, 1 },
	{ "vulkan", TEXT("Vulkan (GPU)"), true,
	  { { LLAMA_URL("llama-b12977-bin-win-vulkan-arm64.zip"), "llama-b12977-bin-win-vulkan-arm64.zip", 26096892ull,
	      "11536dfbebeeecb78a628d7d25cc21cc620f685e90d1493b8cbf334078f79563" } }, 1 },
};

// All read pictures (each has its vision part), all Apache 2.0, revisions pinned.
static const ModelInfo kModels[] = {
	{ "qwen3.5-0.8b", TEXT("Qwen3.5 0.8B"),
	  { HF_URL("ggml-org/Qwen3.5-0.8B-GGUF", "1c0b5292de5ccd62235595d1557c0d70d46c3d9d", "Qwen3.5-0.8B-Q8_0.gguf"),
	    "Qwen3.5-0.8B-Q8_0.gguf", 833590240ull, "49738991d8d1441056f9048043a518bf61ff8c83bb51eed9b621358f7797da30" },
	  { HF_URL("ggml-org/Qwen3.5-0.8B-GGUF", "1c0b5292de5ccd62235595d1557c0d70d46c3d9d", "mmproj-Qwen3.5-0.8B-Q8_0.gguf"),
	    "mmproj-Qwen3.5-0.8B-Q8_0.gguf", 115923616ull, "6c956be1be0cedf25f0c0452c0ec3d084608a5207ffca064f28ced88ace4d84d" },
	  2, 2 },
	{ "qwen3.5-2b", TEXT("Qwen3.5 2B"),
	  { HF_URL("unsloth/Qwen3.5-2B-GGUF", "f6d5376be1edb4d416d56da11e5397a961aca8ae", "Qwen3.5-2B-Q4_K_M.gguf"),
	    "Qwen3.5-2B-Q4_K_M.gguf", 1280835840ull, "aaf42c8b7c3cab2bf3d69c355048d4a0ee9973d48f16c731c0520ee914699223" },
	  { HF_URL("unsloth/Qwen3.5-2B-GGUF", "f6d5376be1edb4d416d56da11e5397a961aca8ae", "mmproj-F16.gguf"),
	    "mmproj-F16.gguf", 668227264ull, "7035e9cb8d7c6a9681d07eef9a364783e86ea4cd73faab2eabb4f43a101830c7" },
	  3, 3 },
	{ "qwen3.5-4b", TEXT("Qwen3.5 4B"),
	  { HF_URL("ggml-org/Qwen3.5-4B-GGUF", "8d43d974efc48399cb58957ad49c8b26bf5a109c", "Qwen3.5-4B-Q4_K_M.gguf"),
	    "Qwen3.5-4B-Q4_K_M.gguf", 3032091584ull, "217002fa8008ef4fc6d548353a3aebef055a96e6ff8e0e2c0953ef8254a89c14" },
	  { HF_URL("ggml-org/Qwen3.5-4B-GGUF", "8d43d974efc48399cb58957ad49c8b26bf5a109c", "mmproj-Qwen3.5-4B-Q8_0.gguf"),
	    "mmproj-Qwen3.5-4B-Q8_0.gguf", 366894560ull, "5a5ba634d46f9888599963bfc52194eadf099e1efdbee46d71957d911cf62654" },
	  5, 5 },
	{ "qwen3.5-9b", TEXT("Qwen3.5 9B"),
	  { HF_URL("unsloth/Qwen3.5-9B-GGUF", "3885219b6810b007914f3a7950a8d1b469d598a5", "Qwen3.5-9B-Q4_K_M.gguf"),
	    "Qwen3.5-9B-Q4_K_M.gguf", 5680522464ull, "03b74727a860a56338e042c4420bb3f04b2fec5734175f4cb9fa853daf52b7e8" },
	  { HF_URL("unsloth/Qwen3.5-9B-GGUF", "3885219b6810b007914f3a7950a8d1b469d598a5", "mmproj-F16.gguf"),
	    "mmproj-F16.gguf", 918166080ull, "f70dc3509053962b0d0d3ee8a7eacebf5d60aa560cad78254ae8698516ae029f" },
	  8, 8 },
	{ "gemma-4-e2b", TEXT("Gemma 4 E2B"),
	  { HF_URL("ggml-org/gemma-4-E2B-it-GGUF", "2a8538c2e2d4687953a86c422c7c623cfd022880", "gemma-4-E2B-it-Q4_0.gguf"),
	    "gemma-4-E2B-it-Q4_0.gguf", 2841481184ull, "8e30dff3ac4c8434c49a7036fa15564bdbb6044e42bf04550bf1a096ad7e6a52" },
	  { HF_URL("ggml-org/gemma-4-E2B-it-GGUF", "2a8538c2e2d4687953a86c422c7c623cfd022880", "mmproj-gemma-4-E2B-it-Q8_0.gguf"),
	    "mmproj-gemma-4-E2B-it-Q8_0.gguf", 557368096ull, "042cc2561806cd3b5cb5efb25cab76911e3100c43cc09d854904f921924b1429" },
	  4, 4 },
	{ "gemma-4-e4b", TEXT("Gemma 4 E4B"),
	  { HF_URL("ggml-org/gemma-4-E4B-it-GGUF", "8903cb408c7df39cde2ed15fac397e6d7be92951", "gemma-4-E4B-it-Q4_0.gguf"),
	    "gemma-4-E4B-it-Q4_0.gguf", 4590807392ull, "a555b900214b477d8880e7832e0b8925e139b0159640036b09fe472b6f2097f2" },
	  { HF_URL("ggml-org/gemma-4-E4B-it-GGUF", "8903cb408c7df39cde2ed15fac397e6d7be92951", "mmproj-gemma-4-E4B-it-Q8_0.gguf"),
	    "mmproj-gemma-4-E4B-it-Q8_0.gguf", 559874848ull, "9257f21a0f5358204b4a612cff83fad2e56412f4f607f0049331ce60c0cf9d34" },
	  6, 6 },
};

const std::vector<RuntimeInfo> &Runtimes()
{
	static std::vector<RuntimeInfo> list;
	static bool built = false;
	if (!built)
	{
		built = true;
		const Hardware &hw = DetectHardware();
		// llama.cpp has no 32-bit Windows build; it's a process of its own,
		// so a 32-bit emulator on 64-bit Windows can still run the x64 one.
		if (hw.os64)
		{
			if (hw.arm64)
				list.assign(kRuntimesArm64, kRuntimesArm64 + ARRAYSIZE(kRuntimesArm64));
			else
				list.assign(kRuntimesX64, kRuntimesX64 + ARRAYSIZE(kRuntimesX64));
		}
	}
	return list;
}

const RuntimeInfo *FindRuntime(const char *id)
{
	for (const RuntimeInfo &r : Runtimes())
		if (!strcmp(r.id, id))
			return &r;
	return NULL;
}

const std::vector<ModelInfo> &Models()
{
	static const std::vector<ModelInfo> list(kModels, kModels + ARRAYSIZE(kModels));
	return list;
}

const ModelInfo *FindModel(const char *id)
{
	for (const ModelInfo &m : Models())
		if (!strcmp(m.id, id))
			return &m;
	return NULL;
}

std::wstring TranslateDir()
{
	wchar_t path[MAX_PATH * 2];
	DWORD n = GetModuleFileNameW(NULL, path, ARRAYSIZE(path));
	if (n == 0 || n >= ARRAYSIZE(path))
		return L"translate";
	std::wstring dir(path, n);
	size_t slash = dir.find_last_of(L"\\/");
	dir = (slash == std::wstring::npos) ? L"" : dir.substr(0, slash + 1);
	return dir + L"translate";
}

std::wstring RuntimeDir(const RuntimeInfo &r)
{
	return TranslateDir() + L"\\bin\\" + FromUtf8(r.id);
}

std::wstring ServerExe(const RuntimeInfo &r)
{
	return RuntimeDir(r) + L"\\llama-server.exe";
}

std::wstring ModelPath(const ModelInfo &m, bool mmproj)
{
	return TranslateDir() + L"\\models\\" + FromUtf8(m.id) + L"\\" + FromUtf8(mmproj ? m.mmproj.name : m.model.name);
}

static uint64 FileSize(const std::wstring &path)
{
	WIN32_FILE_ATTRIBUTE_DATA a;
	if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a))
		return 0;
	return ((uint64)a.nFileSizeHigh << 32) | a.nFileSizeLow;
}

bool RuntimeInstalled(const RuntimeInfo &r)
{
	// The marker is written after every zip unpacked, so a half-done
	// install doesn't count.
	const std::wstring marker = RuntimeDir(r) + L"\\installed.txt";
	FILE *f = _wfopen(marker.c_str(), L"rb");
	if (!f)
		return false;
	char buf[64] = {};
	fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	return strncmp(buf, kLlamaBuild, strlen(kLlamaBuild)) == 0 &&
	       GetFileAttributesW(ServerExe(r).c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool ModelInstalled(const ModelInfo &m)
{
	// Hashes were checked when downloaded; a size check is enough here.
	return FileSize(ModelPath(m, false)) == m.model.size && FileSize(ModelPath(m, true)) == m.mmproj.size;
}

bool ModelFileInstalled(const ModelInfo &m)
{
	return FileSize(ModelPath(m, false)) == m.model.size;
}

bool FolderWritable(const std::wstring &dir)
{
	CreateDirectoryW(dir.c_str(), NULL);
	const std::wstring probe = dir + L"\\.write_test";
	HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
	                       FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
	if (h == INVALID_HANDLE_VALUE)
		return false;
	CloseHandle(h);
	return true;
}

static void DetectCpu(Hardware &hw)
{
	HKEY key;
	if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", 0, KEY_READ, &key) == ERROR_SUCCESS)
	{
		wchar_t name[256] = {};
		DWORD size = sizeof(name) - sizeof(wchar_t), type = 0;
		if (RegQueryValueExW(key, L"ProcessorNameString", NULL, &type, (LPBYTE)name, &size) == ERROR_SUCCESS && type == REG_SZ)
		{
			hw.cpu = name;
			while (!hw.cpu.empty() && hw.cpu.back() == L' ')
				hw.cpu.pop_back();
			while (!hw.cpu.empty() && hw.cpu.front() == L' ')
				hw.cpu.erase(hw.cpu.begin());
		}
		RegCloseKey(key);
	}

#if defined(_M_IX86) || defined(_M_X64)
	int r[4];
	__cpuid(r, 0);
	const int max_leaf = r[0];
	__cpuid(r, 1);
	const bool osxsave = (r[2] & (1 << 27)) != 0;
	const bool avx = (r[2] & (1 << 28)) != 0;
	unsigned long long xcr0 = osxsave ? _xgetbv(0) : 0;
	if (max_leaf >= 7)
	{
		__cpuidex(r, 7, 0);
		hw.avx2 = avx && (xcr0 & 6) == 6 && (r[1] & (1 << 5)) != 0;
		hw.avx512 = (xcr0 & 0xE6) == 0xE6 && (r[1] & (1 << 16)) != 0;
	}
#endif

	hw.threads = (int)GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
	DWORD len = 0;
	GetLogicalProcessorInformationEx(RelationProcessorCore, NULL, &len);
	if (len)
	{
		std::vector<BYTE> buf(len);
		if (GetLogicalProcessorInformationEx(RelationProcessorCore, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buf.data(), &len))
		{
			int cores = 0;
			for (DWORD off = 0; off < len;)
			{
				auto *info = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)(buf.data() + off);
				if (info->Relationship == RelationProcessorCore)
					cores++;
				off += info->Size;
			}
			if (cores)
				hw.cores = cores;
		}
	}
	if (hw.threads < hw.cores)
		hw.threads = hw.cores;
}

static void DetectGpus(Hardware &hw)
{
	HMODULE dxgi = LoadLibraryW(L"dxgi.dll");
	if (!dxgi)
		return;
	typedef HRESULT(WINAPI * CreateFactory1)(REFIID, void **);
	auto create = (CreateFactory1)GetProcAddress(dxgi, "CreateDXGIFactory1");
	IDXGIFactory1 *factory = NULL;
	if (create && SUCCEEDED(create(__uuidof(IDXGIFactory1), (void **)&factory)) && factory)
	{
		IDXGIAdapter1 *adapter = NULL;
		for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; i++)
		{
			DXGI_ADAPTER_DESC1 d;
			if (SUCCEEDED(adapter->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
			{
				Gpu g;
				g.name = d.Description;
				g.vendor = d.VendorId;
				g.vram = d.DedicatedVideoMemory;
				hw.gpus.push_back(g);
			}
			adapter->Release();
		}
		factory->Release();
	}
	FreeLibrary(dxgi);
}

static void DetectArch(Hardware &hw)
{
	typedef BOOL(WINAPI * IsWow64Process2Fn)(HANDLE, USHORT *, USHORT *);
	auto fn = (IsWow64Process2Fn)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "IsWow64Process2");
	USHORT process = 0, native = 0;
	if (fn && fn(GetCurrentProcess(), &process, &native))
	{
		hw.arm64 = native == IMAGE_FILE_MACHINE_ARM64;
		hw.os64 = native == IMAGE_FILE_MACHINE_ARM64 || native == IMAGE_FILE_MACHINE_AMD64;
		return;
	}
	SYSTEM_INFO si;
	GetNativeSystemInfo(&si);
	hw.arm64 = si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64;
	hw.os64 = si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 || hw.arm64;
}

const Hardware &DetectHardware()
{
	static Hardware hw;
	static bool done = false;
	if (!done)
	{
		done = true;
		DetectArch(hw);
		DetectCpu(hw);
		MEMORYSTATUSEX ms = { sizeof(ms) };
		if (GlobalMemoryStatusEx(&ms))
			hw.ram = ms.ullTotalPhys;
		DetectGpus(hw);
	}
	return hw;
}

const Gpu *BestGpu(const Hardware &hw)
{
	const Gpu *best = NULL;
	for (const Gpu &g : hw.gpus)
		if (!best || g.vram > best->vram)
			best = &g;
	return best;
}

static const uint64 GB = 1024ull * 1024 * 1024;

int RecommendPreset(const Hardware &hw)
{
	const Gpu *g = BestGpu(hw);
	// Dedicated memory only: integrated GPUs report a sliver and share RAM,
	// where the CPU build is usually as fast.
	if (g && g->vram >= 6 * GB - GB / 4)
		return TR_PRESET_STRONG_GPU;
	if (g && g->vram >= 3 * GB - GB / 4)
		return TR_PRESET_WEAK_GPU;
	if (hw.avx2 && hw.cores >= 4 && hw.ram >= 8 * GB - GB)
		return TR_PRESET_FAST_CPU;
	return TR_PRESET_OLD_CPU;
}

void ApplyPreset(int preset, WinTranslateConfig &cfg, const Hardware &hw, bool ocr_ready)
{
	const char *runtime = "cpu", *model = "qwen3.5-2b", *translator = "";
	int reader = ocr_ready ? TR_READER_OCR : TR_READER_VISION_SCREEN;
	bool pause = false;
	int detail = 2, scan = 300;

	switch (preset)
	{
	case TR_PRESET_OLD_CPU:
		// Smallest model; the game waits while it works, so nothing is missed.
		model = "qwen3.5-0.8b";
		pause = true;
		scan = 500;
		break;
	case TR_PRESET_FAST_CPU:
		// A picture through the model on a CPU takes seconds: wait for it.
		pause = !ocr_ready;
		break;
	case TR_PRESET_WEAK_GPU:
		runtime = "vulkan";
		reader = ocr_ready ? TR_READER_VISION_BOXES : TR_READER_VISION_SCREEN;
		detail = 3;
		scan = 250;
		break;
	case TR_PRESET_STRONG_GPU:
	{
		// A small model reads, a bigger one translates: 2B + 4B fit in 8 GB,
		// 4B + 9B want 12.
		const Gpu *g = BestGpu(hw);
		runtime = "vulkan";
		const bool big = g && g->vram >= 12 * GB - GB / 2;
		model = big ? "qwen3.5-4b" : "qwen3.5-2b";
		translator = big ? "qwen3.5-9b" : "qwen3.5-4b";
		reader = ocr_ready ? TR_READER_VISION_BOXES : TR_READER_VISION_SCREEN;
		detail = 3;
		scan = 200;
		break;
	}
	default:
		return;
	}

	strcpy(cfg.Runtime, runtime);
	strcpy(cfg.Model, model);
	strcpy(cfg.Translator, translator);
	cfg.Reader = reader;
	cfg.Trigger = TR_TRIGGER_AUTO;
	cfg.PauseWhileTranslating = pause;
	cfg.VisionDetail = detail;
	cfg.ScanIntervalMs = scan;
	cfg.Threads = 0;
	cfg.GpuLayers = TR_GPU_LAYERS_AUTO;
	cfg.Preset = preset;
}

}
