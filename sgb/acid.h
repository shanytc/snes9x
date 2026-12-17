/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#ifndef _SGB_ACID_H_
#define _SGB_ACID_H_

// GB Emulator Shootout test runner ("Acid Tests"). Drives the SGB core
// through every ROM listed in acid/manifest.txt and screenshot-compares the
// GB framebuffer against the suite's reference PNGs, using the shootout's
// own rule: both sides converted to grayscale, pass when no pixel differs
// by more than 50/255. Shared by the win32 Emulation menu entry and the
// headless sgb/tests/acid_test CLI.

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

// Xlib #defines None and Status; keep them out of these declarations.
#pragma push_macro("None")
#pragma push_macro("Status")
#undef None
#undef Status

namespace AcidTests {

// SGB2 rows are not in the manifest: LoadManifest adds one per SGB test.
enum class Model : uint8_t { DMG, CGB, SGB, SGB2 };
constexpr int kModelCount = 4;

inline bool IsSgbModel(Model m) { return m == Model::SGB || m == Model::SGB2; }

enum class Status : uint8_t
{
	Pass,   // matched a pass image
	Fail,   // matched a fail image, or timed out with pass images defined
	Info,   // informational test (no pass images) ran to completion
	Error   // ROM missing / reference unreadable / load failure
};

struct Test
{
	std::string name;
	Model       model   = Model::DMG;
	double      runtime = 1.0;    // seconds at real hardware speed
	std::string rom;              // path relative to the acid directory
	std::vector<std::string> pass_images;
	std::vector<std::string> fail_images;
	// First path segment of the name ("blargg", "mooneye", ...).
	std::string suite;
	// Per-CGB-revision expectations from the manifest ("C=img;D=hwfail"):
	// another reference picture, "hwfail" (that chip fails the test too) or
	// "none" (no reference for that chip). Empty: the same on every revision.
	std::string revisions;
};

// "E" / "C" / "D" for a CGB revision as RunOptions::cgb_rev numbers them.
const char *CgbRevisionName(int cgb_rev);
// "CPU CGB E, DMG automatic" - the chips a run used, for reports and status.
std::string RevisionDescription(int cgb_rev, int dmg_rev);

// Bit for a model in Filter::models.
constexpr unsigned ModelBit(Model m) { return 1u << static_cast<unsigned>(m); }

// "DMG" / "CGB" / "SGB" / "SGB2".
const char *ModelName(Model m);

// Name suffix of the SGB2 twin LoadManifest adds for each SGB test.
constexpr const char *kSgb2Suffix = " (SGB2)";

// First argument that turns an emulator binary into an SGB test child.
constexpr const char *kSgbChildFlag = "-acidsgbchild";

// Child stdout records, one tag byte each. Frame: flags (bit 0 = the BIOS
// still holds the GB) + 160x144 shade indices. Error: u16 LE length + text.
constexpr uint8_t kChildFrame = 'F', kChildSerial = 'S', kChildError = 'E';
constexpr uint8_t kChildBooting = 0x01;

// "PASS" / "FAIL" / "INFO" / "ERROR".
const char *StatusName(Status s);

// Which tests a run covers, mirroring the shootout's --test/--model command
// line. A default-constructed Filter matches everything.
struct Filter
{
	std::string text;                 // substring of the name, case-insensitive
	std::vector<std::string> suites;  // case-insensitive; empty = every suite
	unsigned    models = 0;           // ModelBit mask; 0 = every model

	bool Empty() const
	{
		return text.empty() && suites.empty() && models == 0;
	}
	bool Matches(const Test &t) const;
	std::string Describe() const;     // for report headers; "all tests" when empty
};

// Layout under the acid directory: ROMs in tests/, screenshots in
// baseline/<name>/ sharing one set of relative paths, so a second opinion
// is just another folder beside default/.
constexpr const char *kRomDir          = "tests";
constexpr const char *kBaselineDir     = "baseline";
constexpr const char *kDefaultBaseline = "default";

std::string RomPath(const std::string &acid_dir, const std::string &rom);
std::string BaselinePath(const std::string &acid_dir, const std::string &name);
std::string ImagePath(const std::string &acid_dir, const std::string &baseline,
                      const std::string &image);

// A captured GB frame: 160x144 RGB triplets, row 0 at the top. Empty when
// the test never got far enough to render one.
constexpr int kShotWidth  = 160;
constexpr int kShotHeight = 144;

struct Result
{
	Status      status = Status::Error;
	int         frames = 0;       // frames emulated until the decision
	std::string detail;           // error text / serial excerpt on failure
	// The frame the verdict was taken on - the matching one for a pass,
	// the last one rendered otherwise. Same picture the shootout's report
	// shows beside each test.
	std::vector<uint8_t> shot;
};

// How a captured frame compares with a baseline's.
enum class Match : uint8_t
{
	None,      // no baseline loaded
	Same,      // within the shootout's tolerance
	Differs,
	NoImage,   // the baseline has nothing for this test
	NoFrame,   // this test has not been run, so there is nothing to compare
	// The test defines no reference at all - an informational one - so no
	// baseline is expected to hold a screen for it.
	NoRef
};

const char *MatchName(Match m);   // "same" / "differs" / "missing" / ...

// The shootout's screenshot rule applied to two RGB frames: both sides to
// grayscale, a pixel counts as different when it is over 50/255 off.
// Returns how many are, so a near miss reads differently from a blank
// screen. -1 when the buffers are not both `count` pixels.
int DiffPixels(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b,
               int count);

// Called as tests finish (and periodically while they run). test_index and
// frames_done both carry the number completed so far - with several cores
// running there is no single "current" test. Return false to cancel.
using ProgressFn = bool (*)(void *user, int test_index, int test_count,
                            const Test &test, int frames_done, int frames_total);

// Called once per finished test.
using ResultFn = void (*)(void *user, int test_index, const Test &test,
                          const Result &result);

// Called when a worker picks a test up, before its first frame. With N
// threads, N tests are in flight between their StartFn and their ResultFn.
using StartFn = void (*)(void *user, int test_index, const Test &test);

// Called every so often for a test that is still running, so a caller can
// show it advancing rather than just sitting there.
using RunningFn = void (*)(void *user, int test_index, int frames_done,
                           int frames_total);

struct RunOptions
{
	const char *acid_dir = "acid";  // directory holding manifest.txt + ROMs
	Filter      filter;             // which manifest tests to run
	bool        dump_failures = false; // write _failures/<name>.ppm frames
	// Report written next to the manifest when the run ends. Set to null to
	// write nothing; ".json"/".html" pick those formats.
	const char *report   = "results.txt";
	ProgressFn  progress  = nullptr;
	ResultFn    on_result = nullptr;
	StartFn     on_start  = nullptr;
	RunningFn   on_running = nullptr;
	// Set by the caller to hold every worker between frames. Cancelling
	// still takes effect while it is set.
	const std::atomic<bool> *pause = nullptr;
	void       *user      = nullptr;
	// Cores to run tests on at once. 0 picks one per hardware thread.
	// Each gets its own emulator instance; the ROMs are independent.
	int         threads   = 0;
	// Boot ROM images DMG and CGB tests start through - the ones the
	// emulator stages from the BIOS Manager - so a run boots the way File ->
	// Load Game does. Empty: BIOS-less, the post-boot state synthesised.
	std::vector<uint8_t> dmg_boot;
	std::vector<uint8_t> cgb_boot;
	// SGB tests run in a child SNES process (acidsgb.h) on the BIOS Manager's
	// SGB BIOS; an empty BIOS path or no child program runs them BIOS-less.
	std::string sgb_child;       // program started with kSgbChildFlag + args
	std::string sgb1_bios, sgb2_bios;
	std::string sgb1_boot, sgb2_boot;   // GB-side boot ROMs, may be empty
	// Hide the NRx2 zombie glitch, as the emulator's Sound setting does.
	// The samesuite channel_*_nrx2 / volume tests fail with it on, on
	// hardware-exact grounds: they measure the glitch.
	bool        suppress_nrx = false;
	// Chip revision the cores run (Emulator::SetHwRevision numbering):
	// CGB 0 = CPU CGB E, 1 = C, 2 = D; DMG 0 = automatic, 1 = DMG-CPU-08.
	// A test's per-revision expectation follows cgb_rev.
	int         cgb_rev = 0;
	int         dmg_rev = 0;
};

struct Summary
{
	int total = 0, passed = 0, failed = 0, info = 0, errors = 0, cancelled = 0;
};

// Parse acid/manifest.txt. Returns false with a message in `err`.
bool LoadManifest(const char *acid_dir, std::vector<Test> &out, std::string &err);

// Every suite named in `tests`, in first-seen (manifest) order.
std::vector<std::string> SuitesOf(const std::vector<Test> &tests);

// One emulator core per hardware thread, the runner's default.
int DefaultThreadCount();

// Any ACID_* timing overrides present in the environment, as "NAME=VALUE"
// separated by spaces. These retune the GB core, so a run that inherited
// one is not comparable with a run that did not - the runner reports them
// rather than letting them change results silently. Empty when clean.
std::string EnvOverrides();

// Run every (filtered) manifest test and write RunOptions::report next to
// the manifest. Tests are spread over RunOptions::threads private emulator
// instances, so the caller's own GB session is left alone. Every callback -
// start, progress and result - is invoked on the calling thread, whichever
// worker the work happened on.
Summary Run(const RunOptions &opts);

// Run a caller-supplied set of tests, already filtered and in the order the
// caller wants to see them; the indices handed to the callbacks are into
// `tests`. Run() is this with the manifest loaded and the filter applied.
// `results` receives one entry per test when non-null - the verdict a
// report needs. Cancelled tests keep their default Error/0-frame entry.
Summary RunTests(const std::vector<Test> &tests, const RunOptions &opts,
                 std::vector<Result> *results = nullptr);

} // namespace AcidTests

#pragma pop_macro("Status")
#pragma pop_macro("None")

#endif
