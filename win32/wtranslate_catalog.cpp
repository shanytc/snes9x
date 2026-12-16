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

// ONNX Runtime v1.31.1; the 32-bit build stops at 1.22.1 (C API 22).
static const OrtRuntimeInfo kOrtX64 = { { "https://github.com/microsoft/onnxruntime/releases/download/v1.31.1/onnxruntime-win-x64-1.31.1.zip", "onnxruntime-win-x64-1.31.1.zip", 82929944ull,
	"5869e26bb25314375f2d5ef1877e3ea06b1543d6c710e6e4a1ec2f7177ab4b2c" }, "onnxruntime-win-x64-1.31.1/lib/onnxruntime.dll", 16 };
static const OrtRuntimeInfo kOrtArm64 = { { "https://github.com/microsoft/onnxruntime/releases/download/v1.31.1/onnxruntime-win-arm64-1.31.1.zip", "onnxruntime-win-arm64-1.31.1.zip", 85851069ull,
	"817f4129073f84f81cde3ff92b1a4e06d007691e7208deed08a8b6d6df143f7f" }, "onnxruntime-win-arm64-1.31.1/lib/onnxruntime.dll", 16 };
static const OrtRuntimeInfo kOrtX86 = { { "https://github.com/microsoft/onnxruntime/releases/download/v1.22.1/onnxruntime-win-x86-1.22.1.zip", "onnxruntime-win-x86-1.22.1.zip", 72552355ull,
	"da9fe96efacb0d1b9f4ae0b8f69f9694b6b3f673fc2a697c6b932679610ed292" }, "onnxruntime-win-x86-1.22.1/lib/onnxruntime.dll", 16 };

// Opus-MT (Helsinki-NLP, CC-BY 4.0) as ONNX by Xenova, revisions pinned.
static const PackInfo kPacks[] = {
	{ "ja-en", "ja", "en", {
		{ HF_URL("Xenova/opus-mt-ja-en", "1a906cfaaf7c8f4193f67f5885c082aa6dbd9d16", "onnx/encoder_model_quantized.onnx"), "encoder_model_quantized.onnx", 50705822ull, "345262b16bcdda1468b0f3380c112b7ce79f731176b4b1d21f6edd5b2ae0d25c" },
		{ HF_URL("Xenova/opus-mt-ja-en", "1a906cfaaf7c8f4193f67f5885c082aa6dbd9d16", "onnx/decoder_model_merged_quantized.onnx"), "decoder_model_merged_quantized.onnx", 58001744ull, "b304d0014e4e1575437b6af95467b6cb54405d923732d8359113bd6dbbee93c0" },
		{ HF_URL("Xenova/opus-mt-ja-en", "1a906cfaaf7c8f4193f67f5885c082aa6dbd9d16", "source.spm"), "source.spm", 781853ull, "d0b5c3b10b5959f056ff2c86e2f2356129242ff1fc72d3a4a34d6a8c0eee4e57" },
		{ HF_URL("Xenova/opus-mt-ja-en", "1a906cfaaf7c8f4193f67f5885c082aa6dbd9d16", "vocab.json"), "vocab.json", 1622775ull, "a1667b43d021e09c76f385101bd473f20b5691a12cdca7dda43e4a8daff20021" },
		{ HF_URL("Xenova/opus-mt-ja-en", "1a906cfaaf7c8f4193f67f5885c082aa6dbd9d16", "config.json"), "config.json", 1376ull, "d35476f1d3858883feec67e5a63ddc387452a70fda9c8e26db99c71aa2ad6a34" },
	} },
	{ "zh-en", "zh", "en", {
		{ HF_URL("Xenova/opus-mt-zh-en", "39d480d52a9ea3065a1f117adfe4dbc55de10e6f", "onnx/encoder_model_quantized.onnx"), "encoder_model_quantized.onnx", 52899742ull, "84d5e171b626bc8b6b220d022ac58696e9528c25deeacca62b5cbf4364547a99" },
		{ HF_URL("Xenova/opus-mt-zh-en", "39d480d52a9ea3065a1f117adfe4dbc55de10e6f", "onnx/decoder_model_merged_quantized.onnx"), "decoder_model_merged_quantized.onnx", 60212804ull, "c6b7f04ff1ba0fbd1bf6852599b4c0cad6fe512d57cd887f44ef36cf705424cb" },
		{ HF_URL("Xenova/opus-mt-zh-en", "39d480d52a9ea3065a1f117adfe4dbc55de10e6f", "source.spm"), "source.spm", 804677ull, "e27a3a1b539f4959ec72ea60e453f49156289f95d4e6000b29332efc45616203" },
		{ HF_URL("Xenova/opus-mt-zh-en", "39d480d52a9ea3065a1f117adfe4dbc55de10e6f", "vocab.json"), "vocab.json", 1747906ull, "08a119a1defd522fa047cb5e3bfe3e89633e96caa38ced0dc9cee7ef1021a011" },
		{ HF_URL("Xenova/opus-mt-zh-en", "39d480d52a9ea3065a1f117adfe4dbc55de10e6f", "config.json"), "config.json", 1389ull, "293d318fce41dbf04114eac45037bb88a32d7c4ee21011a75e24a8b98ca45ad1" },
	} },
	{ "ko-en", "ko", "en", {
		{ HF_URL("Xenova/opus-mt-ko-en", "d9fa1ac6008242100fecb4fff9b0a5917a1be81f", "onnx/encoder_model_quantized.onnx"), "encoder_model_quantized.onnx", 52899741ull, "210e1d2cb5b457cdeeffe288099cc9d1df9f13c35dc3d39fde4ba252af877380" },
		{ HF_URL("Xenova/opus-mt-ko-en", "d9fa1ac6008242100fecb4fff9b0a5917a1be81f", "onnx/decoder_model_merged_quantized.onnx"), "decoder_model_merged_quantized.onnx", 60212803ull, "e131732653a6d3cec42a8b65f8844980042b036bdaca931446bc4b3530bc3506" },
		{ HF_URL("Xenova/opus-mt-ko-en", "d9fa1ac6008242100fecb4fff9b0a5917a1be81f", "source.spm"), "source.spm", 841805ull, "c9496f7c2be9aecb84c751ae9f35a875915dde8e3892f652a5c76811ab2a0f49" },
		{ HF_URL("Xenova/opus-mt-ko-en", "d9fa1ac6008242100fecb4fff9b0a5917a1be81f", "vocab.json"), "vocab.json", 1849870ull, "97197044d4803c664a37f8ca2ced9c3405b8a3df6b262a12da22d990b0d756cd" },
		{ HF_URL("Xenova/opus-mt-ko-en", "d9fa1ac6008242100fecb4fff9b0a5917a1be81f", "config.json"), "config.json", 1389ull, "8260080db48141328ae198ede2b25483fa4a6f46dc2859784d6e21c188865e43" },
	} },
	{ "en-ar", "en", "ar", {
		{ HF_URL("Xenova/opus-mt-en-ar", "034a684356c19021a187cda4d7f823298b913921", "onnx/encoder_model_quantized.onnx"), "encoder_model_quantized.onnx", 51773854ull, "53c354d87ced44b39085fe8a46a25f09ea4578d442dbce9663f3977228f8a04e" },
		{ HF_URL("Xenova/opus-mt-en-ar", "034a684356c19021a187cda4d7f823298b913921", "onnx/decoder_model_merged_quantized.onnx"), "decoder_model_merged_quantized.onnx", 59078120ull, "c0e553b0c26611780c70417c9b4c1ca7169e9cdb18ba9e649197efb017af9f02" },
		{ HF_URL("Xenova/opus-mt-en-ar", "034a684356c19021a187cda4d7f823298b913921", "source.spm"), "source.spm", 801074ull, "81ac8f4d4ee271f4109eac67560a31f9c2d555463ba5eb95c32c6deee8ae819d" },
		{ HF_URL("Xenova/opus-mt-en-ar", "034a684356c19021a187cda4d7f823298b913921", "vocab.json"), "vocab.json", 2243581ull, "8b74af9e4c1ec122b8d06362db6c38795e10ca2b0156b2110cf08d4716744b76" },
		{ HF_URL("Xenova/opus-mt-en-ar", "034a684356c19021a187cda4d7f823298b913921", "config.json"), "config.json", 1389ull, "8135d646cd810090349e8833b7ba593ac3b72d632f8858cb34925bdbcb6a1bea" },
	} },
	{ "en-cs", "en", "cs", {
		{ HF_URL("Xenova/opus-mt-en-cs", "ed163ca109a93297e2f055eb3397bd33230141ad", "onnx/encoder_model_quantized.onnx"), "encoder_model_quantized.onnx", 51623838ull, "5ca546c92abb310fc14e5dcfc421252a83b1595ca91d117cac9afda7ab7d7c38" },
		{ HF_URL("Xenova/opus-mt-en-cs", "ed163ca109a93297e2f055eb3397bd33230141ad", "onnx/decoder_model_merged_quantized.onnx"), "decoder_model_merged_quantized.onnx", 58926932ull, "a56fdbde5ee225f0e318cad4a1dae98a4831b8f283a2128e72353849a7f614f6" },
		{ HF_URL("Xenova/opus-mt-en-cs", "ed163ca109a93297e2f055eb3397bd33230141ad", "source.spm"), "source.spm", 788721ull, "8cb772d24cbd559a9e0c5dfd4726e1201b07497af59189f107dd812bff1909e7" },
		{ HF_URL("Xenova/opus-mt-en-cs", "ed163ca109a93297e2f055eb3397bd33230141ad", "vocab.json"), "vocab.json", 1721470ull, "47ef94974271468a6d5dfddd40db2c5251ff5bfccb8b9fe4eee17ed28ed3e663" },
		{ HF_URL("Xenova/opus-mt-en-cs", "ed163ca109a93297e2f055eb3397bd33230141ad", "config.json"), "config.json", 1376ull, "48ac9f080ff079b5a10ae477482917da6606d2a0743e800c0e87980d54564836" },
	} },
	{ "en-da", "en", "da", {
		{ HF_URL("Xenova/opus-mt-en-da", "33862dc071a5cc43e821e60742553c501c587e77", "onnx/encoder_model_quantized.onnx"), "encoder_model_quantized.onnx", 49791390ull, "0b607addd3d4eb4ab6560cbcdac6f0018bf90b52eee2069412ba9f4a2e00f2f6" },
		{ HF_URL("Xenova/opus-mt-en-da", "33862dc071a5cc43e821e60742553c501c587e77", "onnx/decoder_model_merged_quantized.onnx"), "decoder_model_merged_quantized.onnx", 57080168ull, "0e612107b64044539d273234c9baeea724f47d0523156443426cc781bc9834d0" },
		{ HF_URL("Xenova/opus-mt-en-da", "33862dc071a5cc43e821e60742553c501c587e77", "source.spm"), "source.spm", 788462ull, "08d1d21ea3f6f80f06484db753c1a60238b2acfe4aa0fafd496be869857f697f" },
		{ HF_URL("Xenova/opus-mt-en-da", "33862dc071a5cc43e821e60742553c501c587e77", "vocab.json"), "vocab.json", 1499868ull, "c329aacdc29f1f83df0a4d32ded5858405cccb3ff45558fb2dd0f07d04ad558b" },
		{ HF_URL("Xenova/opus-mt-en-da", "33862dc071a5cc43e821e60742553c501c587e77", "config.json"), "config.json", 1376ull, "9c4c6652a8bfd906673b85194060e4fc13bb5521f7357f3cb573c6d6c37c7947" },
	} },
	{ "en-de", "en", "de", {
		{ HF_URL("Xenova/opus-mt-en-de", "1ca130c44c4c5441ef16d48aae521a424ab644f7", "onnx/encoder_model_quantized.onnx"), "encoder_model_quantized.onnx", 49366942ull, "15834b45fabd2dfb8c6c029b3ca3e7289aeefd90ece798ce42bcf548d1bd3b8d" },
		{ HF_URL("Xenova/opus-mt-en-de", "1ca130c44c4c5441ef16d48aae521a424ab644f7", "onnx/decoder_model_merged_quantized.onnx"), "decoder_model_merged_quantized.onnx", 56652404ull, "8b46a825964cdd182fe47cc780f0fb87d357eae1f47cf20aa63c1c09be5b510c" },
		{ HF_URL("Xenova/opus-mt-en-de", "1ca130c44c4c5441ef16d48aae521a424ab644f7", "source.spm"), "source.spm", 768489ull, "678f2a1177d8389f67b66299762dcc4fc567e89b07e212ba91b0c56daecf47ce" },
		{ HF_URL("Xenova/opus-mt-en-de", "1ca130c44c4c5441ef16d48aae521a424ab644f7", "vocab.json"), "vocab.json", 1389436ull, "d5acea957b265a78554999144459c5e391e0df525864edc8287bc090290baa44" },
		{ HF_URL("Xenova/opus-mt-en-de", "1ca130c44c4c5441ef16d48aae521a424ab644f7", "config.json"), "config.json", 1411ull, "517955ebf66cd6523f9982851dd41771b74fb2d9c00b4933ba2922ac7a63336f" },
	} },
	{ "en-es", "en", "es", {
		{ HF_URL("Xenova/opus-mt-en-es", "4b002a4c7edd54a7ced58877258b87f7efd3f892", "onnx/encoder_model_quantized.onnx"), "encoder_model_quantized.onnx", 52899742ull, "03434edd1147e6c49e22066e9dc5888235e99cc35a6711d1c4ea5b06455d5da9" },
		{ HF_URL("Xenova/opus-mt-en-es", "4b002a4c7edd54a7ced58877258b87f7efd3f892", "onnx/decoder_model_merged_quantized.onnx"), "decoder_model_merged_quantized.onnx", 60212804ull, "58ee5ddd6e22d1693d8722b90c1486afb93700a4376cf28fd74175052ad530ae" },
		{ HF_URL("Xenova/opus-mt-en-es", "4b002a4c7edd54a7ced58877258b87f7efd3f892", "source.spm"), "source.spm", 801636ull, "4dd547c24816a335e7b0b2e63376a8f1b3cbfc671eda5ab808dd44fdadaa8791" },
		{ HF_URL("Xenova/opus-mt-en-es", "4b002a4c7edd54a7ced58877258b87f7efd3f892", "vocab.json"), "vocab.json", 1720044ull, "b074b4cca0036ade5a39ea97faabd534e1015482c480fc2cb02c6481983eb163" },
		{ HF_URL("Xenova/opus-mt-en-es", "4b002a4c7edd54a7ced58877258b87f7efd3f892", "config.json"), "config.json", 1468ull, "499eae1f97eeba63172fc884f92fd727ae803b7ceb79c0f653aa4b011152af2f" },
	} },
	{ "en-fi", "en", "fi", {
		{ HF_URL("Xenova/opus-mt-en-fi", "4e5799273dbd7cce94c1e99cc9d3acb9f191b8eb", "onnx/encoder_model_quantized.onnx"), "encoder_model_quantized.onnx", 52899742ull, "874d962be7b3d5dadae3e98a156b2df0344febaa17809f6f0411ce23a59ff4c3" },
		{ HF_URL("Xenova/opus-mt-en-fi", "4e5799273dbd7cce94c1e99cc9d3acb9f191b8eb", "onnx/decoder_model_merged_quantized.onnx"), "decoder_model_merged_quantized.onnx", 60212804ull, "58759988d510656029ef9ea744efdda9fd66dbfb689333abe7fb29bca7b239f3" },
		{ HF_URL("Xenova/opus-mt-en-fi", "4e5799273dbd7cce94c1e99cc9d3acb9f191b8eb", "source.spm"), "source.spm", 803110ull, "412535c7eb38271082f86d9574881af46057dddaf17be876da8021557104a488" },
		{ HF_URL("Xenova/opus-mt-en-fi", "4e5799273dbd7cce94c1e99cc9d3acb9f191b8eb", "vocab.json"), "vocab.json", 1722260ull, "5b96eb2965f1f9e0d52408bf83bfa113b3ae32cefd1f6d4f8529966db5938ad1" },
		{ HF_URL("Xenova/opus-mt-en-fi", "4e5799273dbd7cce94c1e99cc9d3acb9f191b8eb", "config.json"), "config.json", 1356ull, "ae3b9d95d8e812898f9fdf6b18d0c8a594b2514b604dfb391947bf1086093be4" },
	} },
	{ "en-fr", "en", "fr", {
		{ HF_URL("Xenova/opus-mt-en-fr", "28726206f80896b90035bd99cccd5cc1e151f916", "onnx/encoder_model_quantized.onnx"), "encoder_model_quantized.onnx", 50090398ull, "0a81bdba62f53223740a8c6c6f58e716eba8ea1f92dfa569caf27ed5e3b6a0f7" },
		{ HF_URL("Xenova/opus-mt-en-fr", "28726206f80896b90035bd99cccd5cc1e151f916", "onnx/decoder_model_merged_quantized.onnx"), "decoder_model_merged_quantized.onnx", 57381512ull, "333b244bce16023df04541c8cf9fd60aec9b0569da393c4b831d561897b0bda8" },
		{ HF_URL("Xenova/opus-mt-en-fr", "28726206f80896b90035bd99cccd5cc1e151f916", "source.spm"), "source.spm", 778395ull, "173e9f493a668fe396d599e28d414a201193094e6ffd7a4678e5aab0f6d3d838" },
		{ HF_URL("Xenova/opus-mt-en-fr", "28726206f80896b90035bd99cccd5cc1e151f916", "vocab.json"), "vocab.json", 1458196ull, "f2ba9c69ae20f96b8bd821239a9152be422394f980350b77907cffc183db5f2d" },
		{ HF_URL("Xenova/opus-mt-en-fr", "28726206f80896b90035bd99cccd5cc1e151f916", "config.json"), "config.json", 1411ull, "b522b73fcc86f77981349c1df2a2e041eed0dbcbea4acf2635019cf21d51ffc0" },
	} },
	{ "en-hi", "en", "hi", {
		{ HF_URL("Xenova/opus-mt-en-hi", "7aad72006a1588a9c3485ed6203aed99eebbc872", "onnx/encoder_model_quantized.onnx"), "encoder_model_quantized.onnx", 51337630ull, "3045cd6eaf06db96cff853204d6f0ffeb0c5af238a4f5a87a19fcaa94f7493c4" },
		{ HF_URL("Xenova/opus-mt-en-hi", "7aad72006a1588a9c3485ed6203aed99eebbc872", "onnx/decoder_model_merged_quantized.onnx"), "decoder_model_merged_quantized.onnx", 58638488ull, "8baba43a14b15ca4543d30ab36e7d34f2e516fb9af7e0b83b77a5e6a6f66d198" },
		{ HF_URL("Xenova/opus-mt-en-hi", "7aad72006a1588a9c3485ed6203aed99eebbc872", "source.spm"), "source.spm", 812240ull, "fd4e951487aed00bae6a6c2ee4ef5d8d1db05fd098b19b608046c9334b58d24d" },
		{ HF_URL("Xenova/opus-mt-en-hi", "7aad72006a1588a9c3485ed6203aed99eebbc872", "vocab.json"), "vocab.json", 2221738ull, "be02f5dfb85054d4f25089f6b347b69d32e98ed4c3d181ed0c789904eb1e3d3b" },
		{ HF_URL("Xenova/opus-mt-en-hi", "7aad72006a1588a9c3485ed6203aed99eebbc872", "config.json"), "config.json", 1389ull, "2f7015bbf571018afd1a365d1ade99a648bc89edf3146be93ec0e23cbffd6302" },
	} },
	{ "en-hu", "en", "hu", {
		{ HF_URL("Xenova/opus-mt-en-hu", "1b7df958c1bd8f094eff1ce76d536468923ed7e3", "onnx/encoder_model_quantized.onnx"), "encoder_model_quantized.onnx", 51630494ull, "f78d4af0a91fc534b0d0267e85fc7164d326a7b8fb18f46472e2f70d443230af" },
		{ HF_URL("Xenova/opus-mt-en-hu", "1b7df958c1bd8f094eff1ce76d536468923ed7e3", "onnx/decoder_model_merged_quantized.onnx"), "decoder_model_merged_quantized.onnx", 58933640ull, "b9d9f644444b8cf89aa24e8c4347d247537a25d8d850919843082ce7f44ea9ee" },
		{ HF_URL("Xenova/opus-mt-en-hu", "1b7df958c1bd8f094eff1ce76d536468923ed7e3", "source.spm"), "source.spm", 792289ull, "13cc9fb7021c19589da645e49efe801ac51e9563db22da262156903ddb98cea6" },
		{ HF_URL("Xenova/opus-mt-en-hu", "1b7df958c1bd8f094eff1ce76d536468923ed7e3", "vocab.json"), "vocab.json", 1690844ull, "a298c9bcefb63d18f091ef18d674a6b78a424b910aa6c0df1698dfbb3fb79252" },
		{ HF_URL("Xenova/opus-mt-en-hu", "1b7df958c1bd8f094eff1ce76d536468923ed7e3", "config.json"), "config.json", 1376ull, "83a2546555e427ab63c2afb161d5c4ff2e2ca4bc108c186750f7d2b7f3a4488b" },
	} },
	{ "en-id", "en", "id", {
		{ HF_URL("Xenova/opus-mt-en-id", "b3b41f654c2fb3286d007dee1da7b0f47fd27d82", "onnx/encoder_model_quantized.onnx"), "encoder_model_quantized.onnx", 47674781ull, "9bfc9cf0f400f86ec11da24b2f56380fcfabab17fb2dbcf7bb4c1754b7076e24" },
		{ HF_URL("Xenova/opus-mt-en-id", "b3b41f654c2fb3286d007dee1da7b0f47fd27d82", "onnx/decoder_model_merged_quantized.onnx"), "decoder_model_merged_quantized.onnx", 54947023ull, "0a59ebfe85137a21055d9f73d9f83a59487f0cff31db452c7db3b6cdeca8e7c2" },
		{ HF_URL("Xenova/opus-mt-en-id", "b3b41f654c2fb3286d007dee1da7b0f47fd27d82", "source.spm"), "source.spm", 795925ull, "e88300911c2c573ec5526777a1e84bae698d20925b82dcef9c7248bb0e537ed0" },
		{ HF_URL("Xenova/opus-mt-en-id", "b3b41f654c2fb3286d007dee1da7b0f47fd27d82", "vocab.json"), "vocab.json", 1366984ull, "cda834905a5d478c54a73abc98cc9155dc58217baa130cdf165411265b760d6b" },
		{ HF_URL("Xenova/opus-mt-en-id", "b3b41f654c2fb3286d007dee1da7b0f47fd27d82", "config.json"), "config.json", 1376ull, "dc133cd3b445e4af3808fb7bfac9a0424611a10da64b94668f6865b28d4214f4" },
	} },
	{ "en-it", "en", "it", {
		{ HF_URL("Xenova/opus-mt-en-it", "075406e3c8c2c30634d4a1bd8f00c21d9e162011", "onnx/encoder_model_quantized.onnx"), "encoder_model_quantized.onnx", 60597150ull, "b51c5110c7ba356ef01ee400d427afe162e657de1d7a2e9a40deedd811b49e6f" },
		{ HF_URL("Xenova/opus-mt-en-it", "075406e3c8c2c30634d4a1bd8f00c21d9e162011", "onnx/decoder_model_merged_quantized.onnx"), "decoder_model_merged_quantized.onnx", 67970348ull, "f9db146ed7665ea7d437dc4df564e3af5df923366de4d52aaf2c4b4e3e4ae4f1" },
		{ HF_URL("Xenova/opus-mt-en-it", "075406e3c8c2c30634d4a1bd8f00c21d9e162011", "source.spm"), "source.spm", 789468ull, "2efff2c37e51842c2817a6770280979b5dd803cebbe2928e576d42a888f89537" },
		{ HF_URL("Xenova/opus-mt-en-it", "075406e3c8c2c30634d4a1bd8f00c21d9e162011", "vocab.json"), "vocab.json", 2511647ull, "40c98ffc0013f2f09ed9127418131738ad9c2de4d8f7f52d52532332bb2bf78c" },
		{ HF_URL("Xenova/opus-mt-en-it", "075406e3c8c2c30634d4a1bd8f00c21d9e162011", "config.json"), "config.json", 1376ull, "1cf40ab3aa16e8b6ea7c9766981de1da705a161564c0d5ad187c1e62e5c8ee85" },
	} },
	{ "en-nl", "en", "nl", {
		{ HF_URL("Xenova/opus-mt-en-nl", "c3a0541231a7329b4492809fc2bd7ab7d2ceb0bc", "onnx/encoder_model_quantized.onnx"), "encoder_model_quantized.onnx", 53937565ull, "0febb990f8ca8ed9fd3e0017dfcb55ec5293999f20ead81d2bb4370e9e3120ff" },
		{ HF_URL("Xenova/opus-mt-en-nl", "c3a0541231a7329b4492809fc2bd7ab7d2ceb0bc", "onnx/decoder_model_merged_quantized.onnx"), "decoder_model_merged_quantized.onnx", 61258735ull, "5f8034fddc4cdcb6fa6c3b64a06e1cd9b1955c0c6dcd13e0e47610ab99ac4a99" },
		{ HF_URL("Xenova/opus-mt-en-nl", "c3a0541231a7329b4492809fc2bd7ab7d2ceb0bc", "source.spm"), "source.spm", 789525ull, "d05781fde84b8793191528a7a176e1b17f96265388f602379ee6ae3139f59141" },
		{ HF_URL("Xenova/opus-mt-en-nl", "c3a0541231a7329b4492809fc2bd7ab7d2ceb0bc", "vocab.json"), "vocab.json", 1794274ull, "b1fba91c620564d90848c5f77b03f13d17949790f8e7c7741e4a8ea13b8b0d91" },
		{ HF_URL("Xenova/opus-mt-en-nl", "c3a0541231a7329b4492809fc2bd7ab7d2ceb0bc", "config.json"), "config.json", 1376ull, "3469caf791a6a038451e418d4254434087c94afc7d9676c03d38b9c64ce258c5" },
	} },
	{ "en-ro", "en", "ro", {
		{ HF_URL("Xenova/opus-mt-en-ro", "3d816891778276930df2a45cbfb70689b3fe8981", "onnx/encoder_model_quantized.onnx"), "encoder_model_quantized.onnx", 50105246ull, "843d42689aeba847c71e88863d9d6fbba43cac21d115f375e90afc9922ceadc6" },
		{ HF_URL("Xenova/opus-mt-en-ro", "3d816891778276930df2a45cbfb70689b3fe8981", "onnx/decoder_model_merged_quantized.onnx"), "decoder_model_merged_quantized.onnx", 57396476ull, "fc8721ac95b9b8fb156a76c5515a98e79162ac4749de4862669b0d654d682966" },
		{ HF_URL("Xenova/opus-mt-en-ro", "3d816891778276930df2a45cbfb70689b3fe8981", "source.spm"), "source.spm", 788572ull, "8808225d3a22c80125e8b2935f84d399cc0bffa502bb2aa25e7f279f4af15829" },
		{ HF_URL("Xenova/opus-mt-en-ro", "3d816891778276930df2a45cbfb70689b3fe8981", "vocab.json"), "vocab.json", 1511210ull, "f24171dbbd2c2564271dbe811971ee3482bc6431a74817811dbb4783bb67e331" },
		{ HF_URL("Xenova/opus-mt-en-ro", "3d816891778276930df2a45cbfb70689b3fe8981", "config.json"), "config.json", 1376ull, "32b33c6fb046bd36d26ada3b13c06e00e2b5db14452d10a9f4ae88e9cc76ba64" },
	} },
	{ "en-ru", "en", "ru", {
		{ HF_URL("Xenova/opus-mt-en-ru", "e050376e960175e8ddc5cff85025dc8436cddd68", "onnx/encoder_model_quantized.onnx"), "encoder_model_quantized.onnx", 51628446ull, "97f28d8295d231b7da721ded06fa8c034787df2122cd8f85b904abdc4d15bd53" },
		{ HF_URL("Xenova/opus-mt-en-ru", "e050376e960175e8ddc5cff85025dc8436cddd68", "onnx/decoder_model_merged_quantized.onnx"), "decoder_model_merged_quantized.onnx", 58931576ull, "7efefcd793a5663bc204224a92a123524f3dfe2ffad59e5f73d6734d1b11ad04" },
		{ HF_URL("Xenova/opus-mt-en-ru", "e050376e960175e8ddc5cff85025dc8436cddd68", "source.spm"), "source.spm", 802781ull, "16bebef1389a0b8ab452772c4e35b9e605e5713f8ac7baa71ca701394eaa086d" },
		{ HF_URL("Xenova/opus-mt-en-ru", "e050376e960175e8ddc5cff85025dc8436cddd68", "vocab.json"), "vocab.json", 2726796ull, "5cf0d95d930d8d3e783c9e2f46a72f08b43a18060dab4ddefbcb66a733efedcb" },
		{ HF_URL("Xenova/opus-mt-en-ru", "e050376e960175e8ddc5cff85025dc8436cddd68", "config.json"), "config.json", 1376ull, "db16bf0ea7bac239273214c3b9ab44577884227371a9a25e0191b7baf8d6f167" },
	} },
	{ "en-sv", "en", "sv", {
		{ HF_URL("Xenova/opus-mt-en-sv", "33d522d806c041cdebecd549c558d22a2b9b4ea4", "onnx/encoder_model_quantized.onnx"), "encoder_model_quantized.onnx", 48513438ull, "2477c172f2001ee486f2d21e452c4d74838af973dfb58d00cf53632c2e3f3dba" },
		{ HF_URL("Xenova/opus-mt-en-sv", "33d522d806c041cdebecd549c558d22a2b9b4ea4", "onnx/decoder_model_merged_quantized.onnx"), "decoder_model_merged_quantized.onnx", 55792232ull, "9aa80d76a5c67a89e208367cb0b3315dffbedcc685ce86da0ef9b99442695ee3" },
		{ HF_URL("Xenova/opus-mt-en-sv", "33d522d806c041cdebecd549c558d22a2b9b4ea4", "source.spm"), "source.spm", 790085ull, "70d69a2c08a7a2c18e4529c8ff62886aad2f8fd0e94fedeafe4bafc47a5f0d69" },
		{ HF_URL("Xenova/opus-mt-en-sv", "33d522d806c041cdebecd549c558d22a2b9b4ea4", "vocab.json"), "vocab.json", 1404356ull, "460d831ec477916c208f144b0d2368385d78626b946dca077a3e86ae33f0f644" },
		{ HF_URL("Xenova/opus-mt-en-sv", "33d522d806c041cdebecd549c558d22a2b9b4ea4", "config.json"), "config.json", 1376ull, "5e2d3cf07dc92aa6c6dd82b9d552a4c1d7ef43f60c5054804ac2e4ee232e552d" },
	} },
	{ "en-uk", "en", "uk", {
		{ HF_URL("Xenova/opus-mt-en-uk", "e6ca587292984b343fd829b6430ed55858496525", "onnx/encoder_model_quantized.onnx"), "encoder_model_quantized.onnx", 51151774ull, "234c3738c258b3b7c913452a4ab6203b1a24f459355af8ef563dd4d94792d087" },
		{ HF_URL("Xenova/opus-mt-en-uk", "e6ca587292984b343fd829b6430ed55858496525", "onnx/decoder_model_merged_quantized.onnx"), "decoder_model_merged_quantized.onnx", 58451180ull, "0892312ea1d359fb749b16deb5005246eb17974bd2b5424344b0e9ae83e0a142" },
		{ HF_URL("Xenova/opus-mt-en-uk", "e6ca587292984b343fd829b6430ed55858496525", "source.spm"), "source.spm", 808645ull, "4dc9157e60a15b157c2f3d5f892379b03aed111c9fe8ac7cecba5f2aa56379ef" },
		{ HF_URL("Xenova/opus-mt-en-uk", "e6ca587292984b343fd829b6430ed55858496525", "vocab.json"), "vocab.json", 2490886ull, "e8b45188b1db6a4e0f960813e1bd493948ab0bc4d57b069ea03e77a78b7567d4" },
		{ HF_URL("Xenova/opus-mt-en-uk", "e6ca587292984b343fd829b6430ed55858496525", "config.json"), "config.json", 1376ull, "ebc0566353109870e23f338060577d54803ca5d6eb97f1752d53f7402ab92dfb" },
	} },
	{ "en-vi", "en", "vi", {
		{ HF_URL("Xenova/opus-mt-en-vi", "30bcd461c0d7338ad106b36314d3eedc2d4e998c", "onnx/encoder_model_quantized.onnx"), "encoder_model_quantized.onnx", 47105950ull, "dfcd7a32be3fdd21cbcf5d354520d626f1768fd6e205ca62a6a11a4641d31f36" },
		{ HF_URL("Xenova/opus-mt-en-vi", "30bcd461c0d7338ad106b36314d3eedc2d4e998c", "onnx/decoder_model_merged_quantized.onnx"), "decoder_model_merged_quantized.onnx", 54373748ull, "1cfc6a84f9c189e6928c9710b281fae3f1f42d4ffbba109e7b4ec8e31ceb06dd" },
		{ HF_URL("Xenova/opus-mt-en-vi", "30bcd461c0d7338ad106b36314d3eedc2d4e998c", "source.spm"), "source.spm", 808612ull, "fdd9ab486ca8ea060967105e30db7d8928729c78a67448711d2dd7c3153b37cd" },
		{ HF_URL("Xenova/opus-mt-en-vi", "30bcd461c0d7338ad106b36314d3eedc2d4e998c", "vocab.json"), "vocab.json", 1299764ull, "bcc8bbafeb0b6b58fecf244f8da996da9aa45dbea7871164f9c8ce480507f9fe" },
		{ HF_URL("Xenova/opus-mt-en-vi", "30bcd461c0d7338ad106b36314d3eedc2d4e998c", "config.json"), "config.json", 1389ull, "0c5ab981c2f5a4878c78522c8a61e3d733f5e3be6b1f83b68bbfb7f00e604637" },
	} },
	{ "en-zh", "en", "zh", {
		{ HF_URL("Xenova/opus-mt-en-zh", "046f55aec303cdee3e0318604406d4df20f1e8ea", "onnx/encoder_model_quantized.onnx"), "encoder_model_quantized.onnx", 52899742ull, "d3b7912bf6a9bd27e4c074c2df91d4ff3d5b4bc5f7f6c8d7cc9c805c98fbafee" },
		{ HF_URL("Xenova/opus-mt-en-zh", "046f55aec303cdee3e0318604406d4df20f1e8ea", "onnx/decoder_model_merged_quantized.onnx"), "decoder_model_merged_quantized.onnx", 60212804ull, "023be4f841f4c47cd65fffcbaa81c0d99d7f7e0138f7ba0e03fa220a4e688aff" },
		{ HF_URL("Xenova/opus-mt-en-zh", "046f55aec303cdee3e0318604406d4df20f1e8ea", "source.spm"), "source.spm", 806435ull, "5775ddc9e3ff2fae91554da56468ad35ff56edaba870fea74447bc7234bfdaa8" },
		{ HF_URL("Xenova/opus-mt-en-zh", "046f55aec303cdee3e0318604406d4df20f1e8ea", "vocab.json"), "vocab.json", 1747795ull, "22c957348eed495ee925afc40a36da3e387c8a34a734c8486967c2dca271613e" },
		{ HF_URL("Xenova/opus-mt-en-zh", "046f55aec303cdee3e0318604406d4df20f1e8ea", "config.json"), "config.json", 1503ull, "4727d1229a04f95bf6f39abf949d8080615433d99d6ebd85f81c09edd247d5fa" },
	} },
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

const char *const kPackTranslator = "packs";

const std::vector<PackInfo> &Packs()
{
	static const std::vector<PackInfo> list(kPacks, kPacks + ARRAYSIZE(kPacks));
	return list;
}

const PackInfo *FindPack(const char *id)
{
	for (const PackInfo &p : Packs())
		if (!strcmp(p.id, id))
			return &p;
	return NULL;
}

const OrtRuntimeInfo *OrtRuntime()
{
	// In this process, so the emulator's own build decides.
#if defined(_M_ARM64)
	return &kOrtArm64;
#elif defined(_M_X64)
	return &kOrtX64;
#elif defined(_M_IX86)
	return &kOrtX86;
#else
	return NULL;
#endif
}

static std::wstring OrtDir()
{
	// 32- and 64-bit emulators share the translate folder: one each.
	const OrtRuntimeInfo *r = OrtRuntime();
	const std::string zip = r ? r->zip.name : "";
	return TranslateDir() + L"\\bin\\" + FromUtf8(zip.substr(0, zip.rfind('.')));
}

std::wstring OrtDll()
{
	return OrtDir() + L"\\onnxruntime.dll";
}

bool OrtInstalled()
{
	const OrtRuntimeInfo *r = OrtRuntime();
	return r && FileSize(OrtDll()) > 0;
}

std::wstring PackPath(const PackInfo &p, int file)
{
	return TranslateDir() + L"\\packs\\" + FromUtf8(p.id) + L"\\" + FromUtf8(p.files[file].name);
}

bool PackInstalled(const PackInfo &p)
{
	for (int i = 0; i < PACK_FILES; i++)
		if (FileSize(PackPath(p, i)) != p.files[i].size)
			return false;
	return true;
}

std::string PackLang(const char *code)
{
	std::string c = code ? code : "";
	c = c.substr(0, c.find_first_of("_@"));   // zh_TW, pt_BR, sr@latin: the language
	return c.empty() ? "en" : c;
}

std::vector<const PackInfo *> PackRoute(const std::string &from, const std::string &to)
{
	std::vector<const PackInfo *> route;
	auto find = [](const std::string &a, const std::string &b) -> const PackInfo * {
		for (const PackInfo &p : Packs())
			if (a == p.from && b == p.to)
				return &p;
		return NULL;
	};
	if (from == to)
		return route;
	if (const PackInfo *p = find(from, to))
		route.push_back(p);
	else if (from != "en" && to != "en")
	{
		const PackInfo *a = find(from, "en"), *b = find("en", to);
		if (a && b)
		{
			route.push_back(a);
			route.push_back(b);
		}
	}
	return route;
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
