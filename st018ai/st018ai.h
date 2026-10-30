// ST018 shogi engine, clean-room implementation from spec/ (S1..S8).
#pragma once
#include <cstdint>
#include <iosfwd>
#include <memory>
#include <string>
#include <vector>

namespace st018 {

// ---------------------------------------------------------------------------
// Parameters (spec/PARAMS.md). X(name, element type, array declarator).
// The file name of each entry is "PARAM_" + name; counts come from sizeof.
// ---------------------------------------------------------------------------
#define ST018_PARAM_LIST(X) \
	X(EVP_ESCAPE, int32_t, [9][9]) \
	X(EVP_FOCUS_MARGIN, int32_t, ) \
	X(EVP_FORECAST_MIN, int32_t, ) \
	X(EVP_FORK_KEY, uint8_t, [7]) \
	X(EVP_FORK_SAFE, uint8_t, ) \
	X(EVP_FORK_VAL, int32_t, [7]) \
	X(EVP_KING_KEY, uint8_t, ) \
	X(EVP_KS_BIAS, int32_t, ) \
	X(EVP_KS_BLOCKED, int32_t, ) \
	X(EVP_KS_INIT, int32_t, ) \
	X(EVP_KS_NUM, uint32_t, ) \
	X(EVP_KS_RISK, uint8_t, [3][13]) \
	X(EVP_KS_RISK_BIAS, int32_t, ) \
	X(EVP_KS_RISK_SCALE, int32_t, ) \
	X(EVP_KS_ROOM_BASE, int32_t, ) \
	X(EVP_KS_ROOM_CAP, uint32_t, ) \
	X(EVP_KS_ROOM_FREE, int32_t, [3]) \
	X(EVP_KS_ROOM_QUIET, int32_t, ) \
	X(EVP_KS_SLIDE_DISCOUNT, int32_t, ) \
	X(EVP_KS_TOTAL_NUM, uint32_t, ) \
	X(EVP_LINE_GUARD, uint8_t, ) \
	X(EVP_MARK_MIN, int32_t, ) \
	X(EVP_NULL_BUMP, int32_t, ) \
	X(EVP_PREP_MARK_MIN, int32_t, ) \
	X(EVP_PROMO_KEY, int32_t, [14]) \
	X(EVP_REACH_CONTESTED, int32_t, ) \
	X(EVP_REACH_GAP, int32_t, ) \
	X(EVP_REACH_KEY_SLACK, int32_t, ) \
	X(EVP_REACH_OPEN_MARGIN, int32_t, ) \
	X(EVP_REACH_SAFE, int32_t, ) \
	X(EVP_REACH_SAFE_MARGIN, int32_t, ) \
	X(EVP_REACH_SOLE_BASE, int32_t, ) \
	X(EVP_VAL_DIR_WEIGHT, int32_t, [14][10]) \
	X(EVP_VAL_SELF_WEIGHT, int32_t, [14]) \
	X(EVP_VAL_STUCK_SHIFT, int32_t, [14]) \
	X(EVT_DROP_KEY, uint8_t, [7]) \
	X(EVT_EMPTY_KEY, uint8_t, ) \
	X(EVT_LIMIT_UNATTACKED, uint8_t, ) \
	X(EVT_LONE_MAX, uint8_t, ) \
	X(EVT_MARK_COUNT, uint8_t, ) \
	X(EVT_REMOVED_KEY, uint8_t, ) \
	X(EVT_THREAT_MIN, uint8_t, ) \
	X(EV_ACT_BONUS, int32_t, [14][10]) \
	X(EV_ACT_CAP, int32_t, [14]) \
	X(EV_ACT_KEY_BASE, int32_t, [14]) \
	X(EV_ACT_SELF_WEIGHT, int32_t, [14]) \
	X(EV_ACT_WEIGHT, int32_t, [14][10]) \
	X(EV_CTRL_ATTACK, uint8_t, ) \
	X(EV_CTRL_SELF, uint8_t, ) \
	X(EV_EXPO_CAP_HELD, int32_t, ) \
	X(EV_EXPO_CAP_THREAT, int32_t, ) \
	X(EV_EXPO_MAJORITY, int32_t, ) \
	X(EV_HAND_B, int32_t, [3]) \
	X(EV_HAND_G, int32_t, [5]) \
	X(EV_HAND_L, int32_t, [5]) \
	X(EV_HAND_N, int32_t, [5]) \
	X(EV_HAND_P, int32_t, [19]) \
	X(EV_HAND_R, int32_t, [3]) \
	X(EV_HAND_S, int32_t, [5]) \
	X(EV_KEY_BASE, int32_t, [14]) \
	X(EV_KZ_ADD, uint8_t, [18]) \
	X(EV_KZ_CENTRE, int32_t, [9][9]) \
	X(EV_KZ_LIMIT, uint8_t, [18]) \
	X(EV_MIX_BIAS, int32_t, ) \
	X(EV_MIX_WEIGHT, int32_t, [11]) \
	X(EV_PST, int32_t, [14][9][9]) \
	X(EV_REC_EMPTY_KEY, uint8_t, ) \
	X(EV_SQ_BASE, uint8_t, [9][9]) \
	X(EV_XCHG_MIN_COUNT, uint8_t, ) \
	X(EV_XCHG_UNATTACKED, uint8_t, ) \
	X(QS_INTERPOSE_LIMIT, uint8_t, ) \
	X(QS_MAX_DEPTH, int32_t, ) \
	X(QS_VAL_EMPTY_HAND, uint32_t, ) \
	X(QS_VAL_HAND, uint32_t, ) \
	X(QS_VAL_NO_EVASION, uint32_t, ) \
	X(QS_VAL_START, uint32_t, ) \
	X(S1_SCORE_NO_MOVE, int32_t, ) \
	X(S1_SCORE_ONLY_MOVE, int32_t, ) \
	X(S1_SCORE_QUICK, int32_t, ) \
	X(S1_TSUME_LIMIT, uint8_t, ) \
	X(S1_TSUME_MAX_DEPTH, int32_t, ) \
	X(SR_CAPTURED_SELF, uint8_t, ) \
	X(SR_DEEP_QS, int32_t, ) \
	X(SR_DROP_KEY, uint8_t, [7]) \
	X(SR_EVASION_THREAT_DEPTH, int32_t, [2]) \
	X(SR_FIRST_DEPTH, int32_t, ) \
	X(SR_HORIZON_MATE_DEPTH, int32_t, ) \
	X(SR_HORIZON_THREAT_DEPTH, int32_t, ) \
	X(SR_MATE_PROBE_BUDGET, uint8_t, ) \
	X(SR_MATE_SCORE, int32_t, ) \
	X(SR_MAX_DEPTH, int8_t, [11]) \
	X(SR_ORDER_SHALLOW_MAX, int32_t, ) \
	X(SR_PASS_BONUS, int32_t, ) \
	X(SR_PROBE_ADD_NODE, int32_t, ) \
	X(SR_PROBE_ADD_THREAT, int32_t, ) \
	X(SR_PROBE_CAP, int32_t, ) \
	X(SR_QS_KEEP_MIN, uint32_t, ) \
	X(SR_QUIET_KEEP_MIN, uint32_t, ) \
	X(SR_RANDOM_BITS, uint8_t, [16384]) \
	X(SR_RESEARCH_BAND_MAX, int32_t, [2]) \
	X(SR_RESEARCH_COUNT, int32_t, [3][2]) \
	X(SR_RESEARCH_DEPTH, int32_t, [3][2]) \
	X(SR_RESEARCH_MARGIN, int32_t, [3][2]) \
	X(SR_ROOT_PROBE_DEPTH, uint8_t, [9]) \
	X(SR_SCORE_LIST, int32_t, ) \
	X(SR_SCORE_ORDERED, int32_t, ) \
	X(SR_SCORE_ROOT_MATE, int32_t, ) \
	X(SR_SORT_RUN, int32_t, ) \
	X(SR_TS_FOCUS_SCORE, uint32_t, ) \
	X(SR_TS_HIT_WEIGHT, uint32_t, ) \
	X(SR_TS_KEY_MARGIN, uint32_t, ) \
	X(SR_WIDTH_A, uint8_t, [11]) \
	X(SR_WIDTH_B, uint8_t, [11]) \
	X(SR_WIDTH_C, uint8_t, [11]) \
	X(SR_WIDTH_DEEP, int32_t, ) \
	X(SR_WIDTH_SHALLOW, int32_t, )

struct Params {
#define ST018_DECL(name, type, dims) type name dims;
	ST018_PARAM_LIST(ST018_DECL)
#undef ST018_DECL
	// Loads and validates a parameter file; false + err on any problem.
	bool Load(const std::string &path, std::string &err);
	bool LoadText(const char *text, std::string &err);  // the same format, from memory
	bool LoadFrom(std::istream &in, std::string &err);
	// Writes the file format of spec/README.md (optional comment header first).
	bool Save(const std::string &path, const std::string &header = "") const;
};

// ---------------------------------------------------------------------------
// Board geometry and encodings (S2 1)
// ---------------------------------------------------------------------------
enum Side { BOTTOM = 0, TOP = 1 };
// __builtin_ctz / __builtin_popcount, also for compilers without them
inline int Ctz32(uint32_t x)
{
#if defined(_MSC_VER) && !defined(__clang__)
	int n = 0;
	while (!(x & 1)) {
		x >>= 1;
		n++;
	}
	return n;
#else
	return __builtin_ctz(x);
#endif
}

inline int Popcount32(uint32_t x)
{
#if defined(_MSC_VER) && !defined(__clang__)
	x = x - ((x >> 1) & 0x55555555u);
	x = (x & 0x33333333u) + ((x >> 2) & 0x33333333u);
	return (int)((((x + (x >> 4)) & 0x0F0F0F0Fu) * 0x01010101u) >> 24);
#else
	return __builtin_popcount(x);
#endif
}

// Small helpers several of the engine's files use
constexpr bool STEP = false, SLIDE = true;
inline bool InZone(int c) { return c < 51; }
inline bool Available(uint8_t p) { return (p & 0xC0) == 0; }
inline uint32_t Sub0(uint32_t x, uint32_t y) { return x >= y ? x - y : 0; }
inline uint32_t MinU(uint32_t a, uint32_t b) { return a < b ? a : b; }
inline uint32_t RecKey(uint32_t rec16) { return (rec16 >> 8) & 0xFF; }

constexpr int NSQ = 131;              // square codes 0..130
constexpr uint8_t EMPTY = 0x00;
constexpr uint8_t WALL = 0x80;
constexpr uint8_t SIDE_TOP = 0x20;
constexpr uint8_t SIDE_BOTTOM = 0x40;
constexpr uint8_t KING_BOTTOM = 0x5C;
constexpr uint8_t KING_TOP = 0x3C;

// Kinds: (piece >> 1) & 15
enum Kind {
	K_P = 0, K_PP = 1, K_L = 2, K_PL = 3, K_N = 4, K_PN = 5, K_S = 6, K_PS = 7,
	K_G = 8, K_B = 10, K_PB = 11, K_R = 12, K_PR = 13, K_K = 14
};

// Line classes (S2 7)
constexpr uint8_t LINE_DIAG_A = 0x20, LINE_FILE = 0x40, LINE_DIAG_B = 0x60, LINE_RANK = 0x80;

// Direction indices, BOTTOM's frame (S2 1.3)
enum DirIndex { J_FL = 0, J_F = 1, J_FR = 2, J_L = 3, J_R = 4, J_BL = 5, J_B = 6, J_BR = 7, J_N1 = 8, J_N2 = 9 };
extern const int D[10];               // BOTTOM's code deltas
extern const uint16_t kStepSet[16];   // step directions (bits j, knight 8/9) by kind
extern const uint8_t kSlideSet[16];   // slide directions by kind

inline int Delta(int X, int j) { return X == BOTTOM ? D[j] : -D[j]; }
inline int Bit(int X, int j) { return X == BOTTOM ? j : 16 + j; }
inline int Row(int c) { return c / 10 - 2; }
inline int SqCode(int row, int col) { return (row + 2) * 10 + col + 1; }
inline bool IsPadding(int c) { return c < 21 || c > 109 || c % 10 == 0; }
inline int KindOf(uint8_t p) { return (p >> 1) & 15; }
inline bool IsGoldLike(int k) { return k == K_PP || k == K_PL || k == K_PN || k == K_PS || k == K_G; }
// Line class of direction j (S2 7); 0 for knight jumps.
inline uint8_t LineClass(int j)
{
	static constexpr uint8_t kClass[10] = {LINE_DIAG_A, LINE_FILE, LINE_DIAG_B, LINE_RANK, LINE_RANK, LINE_DIAG_B,
		LINE_FILE, LINE_DIAG_A, 0, 0};
	return kClass[j];
}
// j allowed by pin class cls (0 = all); knight jumps are never on a line.
inline bool OnLine(int j, uint8_t cls) { return cls == 0 || (j < 8 && LineClass(j) == cls); }
// Continue(p, e) of S6 8 by piece byte and code delta + 11 (built from the movement sets).
extern uint8_t gContinue[256][23];

// Byte lanes of 32-bit words
inline uint8_t Lane(uint32_t w, int b) { return (uint8_t)(w >> (8 * b)); }
inline void SetLane(uint32_t &w, int b, uint8_t v) { w = (w & ~(0xFFu << (8 * b))) | ((uint32_t)v << (8 * b)); }
inline void OrLane(uint32_t &w, int b, uint8_t v) { w |= (uint32_t)v << (8 * b); }

// Move word (S2 5.1)
inline int MvFrom(uint32_t m) { return m & 0x7F; }
inline int MvPromo(uint32_t m) { return (m >> 7) & 1; }
inline int MvTo(uint32_t m) { return (m >> 8) & 0x7F; }
inline uint32_t MkMove(int f, int t, int pr) { return (uint32_t)f | (uint32_t)pr << 7 | (uint32_t)t << 8; }

// Observations of one think, for the test driver (spec/README.md).
struct ThinkTrace {
	bool light = false;               // fitter: count random bits, skip the L list
	bool wantRoot = false;            // fitter: record the root list the iterations search
	std::vector<uint32_t> rootList;   // internal move words
	uint32_t randomCount = 0;
	bool haveList = false;
	std::vector<uint16_t> list;       // first GenerateMoves list, encoded (from << 8 | to)
	bool haveQuick = false;
	uint16_t quick = 0;               // QuickSearch result, encoded (0 = none)
	bool haveEval = false;
	int32_t evalSlots[11] = {};       // first full Evaluate: EvalSlot[0..10]
	int32_t evalTotal1 = 0, evalTotal2 = 0;
	uint32_t evalCount = 0;           // full Evaluate entries in the think
	struct Iteration {
		int32_t depth;
		uint16_t move;                // encoded
		int32_t score;
	};
	std::vector<Iteration> iterations;
	std::vector<uint32_t> randoms;    // RandomIndex values read by RandomBit
};

// S6 1.1 move order (also S3 2.1's): direction j, step or slide, by kind.
struct MoveDir {
	int8_t j;
	bool slide;
};
struct MoveOrder {
	int n;
	MoveDir s[8];
};
extern const MoveOrder kMoveOrder[16];
inline int KindIndex(int kind) { return kind <= 8 ? kind : kind - 1; }

// S8 records
struct ThreatRec {                    // T[i]
	uint32_t gain;
	int32_t from, to;
	int32_t extra, line;
};
struct CandRec {                      // Q[i]
	uint32_t v, flag, cover;
	int32_t gain;
	int32_t from, to;
};
struct GainRec {                      // G[i]
	int32_t gain;
	int32_t from, to;
};
struct ForecastSlots {                // slots 5, 6, 7, 8, 10 of one forecast
	int32_t s5, s6, s7, s8, s10;
};

// A search leaf (fitter instrumentation): the state an evaluation ran on and how its value
// reaches the score of the routine that reported it: score = sign * value + offset.
struct LeafSnap {
	bool full;                        // Evaluate (full entry) or EvaluateLeaf
	int32_t sign, offset, value;
	uint8_t board[NSQ];
	uint32_t step[NSQ], slide[NSQ];
	int32_t next[NSQ], prev[NSQ];
	uint8_t hand[2][8];
	int32_t king[2];
	uint8_t pawnFile[2][12];
	uint32_t markA, markB, markC, focus;
};

struct EngineAbort {};                // PollAbort's unwinding to the engine frame
struct MoveNowExit {};                // S5 move-now exit (poll byte 2)

// S4 mate search result: value (0 = no mate) and move.
struct MateResult {
	uint32_t v;
	uint32_t m;
};

// S4 type sets (bit t for type t)
constexpr uint8_t TS_P = 1 << 0, TS_L = 1 << 1, TS_N = 1 << 2, TS_S = 1 << 3, TS_G = 1 << 4, TS_B = 1 << 5,
	TS_R = 1 << 6;
constexpr int SCAN_NONE = -1;

// The large list areas. Their contents never affect a result, so engines may share them
// across thinks without clearing (the fitter does; the test driver gives each engine its own).
struct EngineArenas {
	static constexpr int kMoveArea = 1 << 16;
	static constexpr int kS5Area = 1 << 18;
	std::vector<uint32_t> moveArea, s5Moves;
	std::vector<int32_t> s5Scores;
	EngineArenas() : moveArea(kMoveArea), s5Moves(kS5Area), s5Scores(kS5Area) {}
};

// Parameter reads. A build with ST018_TRACK_READS records every entry read (except the
// random-bit table) into Engine::readBits when that pointer is set.
#ifdef ST018_TRACK_READS
#define PRM(x) (*TrackRead(&P.x))
#else
#define PRM(x) (P.x)
#endif

// Flat element index of each parameter entry (all parameters but SR_RANDOM_BITS).
struct ParamIndex {
	struct Entry {
		const char *name;
		int base, count, elemBytes;
		bool isSigned;
		size_t offset;
	};
	std::vector<Entry> params;          // in PARAMS.md order, SR_RANDOM_BITS excluded
	std::vector<int32_t> offsetToElem;  // byte offset in Params -> element index or -1
	int total = 0;                      // number of tracked elements
	static const ParamIndex &Get();
	int64_t Read(const Params &p, int elem) const;
	void Write(Params &p, int elem, int64_t v) const;  // stored with the type's wrap
	std::string Name(int elem) const;
	const Entry &Of(int elem) const;
};

// ---------------------------------------------------------------------------
// The engine: all chip state plus the routines of S1..S8.
// ---------------------------------------------------------------------------
class Engine {
public:
	explicit Engine(const Params &params, EngineArenas *arenas = nullptr);
	Engine(const Engine &) = delete;
	Engine &operator=(const Engine &) = delete;

	// Bridge-level requests (S1)
	void Upload(const uint8_t bytes[97]);
	uint32_t EngineCall(uint32_t mode, int level, uint32_t randomIndex);  // raw engine result
	uint16_t EncodeMove(uint32_t m) const;                               // from << 8 | to

	ThinkTrace *trace = nullptr;      // set by the driver to collect observations
	uint64_t *readBits = nullptr;     // tracked builds: bitset over ParamIndex elements
	uint32_t evalBudget = 0;          // fitter: abort the think after this many full Evaluates (0 = off)
	uint32_t budgetUsed = 0;
	template <typename T> const T *TrackRead(const T *p) const
	{
		if (readBits)
			MarkRead(p);
		return p;
	}
	void MarkRead(const void *p) const;

	const Params &P;

	// ---- S2 state ----
	// Chip memory order: SquareScratch, Board, PinLine, PinRay, Control (131 words each).
	uint32_t mem[5 * NSQ];
	uint32_t *SquareScratch, *Board, *PinLine, *PinRay, *Control;
	uint32_t StepAtk[NSQ], SlideAtk[NSQ];
	int32_t Next[NSQ], Prev[NSQ];
	uint8_t Hand[2][8];
	int32_t KingSq[2];
	uint8_t PawnFile[2][12];
	static constexpr int kMoveStackCap = 1024;
	uint32_t moveStackBuf[2 + kMoveStackCap];
	uint32_t *MoveStack;              // MoveStack[-2], [-1] exist
	int32_t MoveSP = 0;
	int32_t DepthLeft = 0;
	uint8_t LastMoveWasPawnDrop = 0;
	uint32_t EvalCount = 0, Scratch0 = 0, Scratch1 = 0, Scratch2 = 0;
	int32_t CheckerSq = 0, CheckStep = 0;

	// ---- S1 / S3 request state ----
	uint32_t Mode = 0;
	int Level = 0;
	uint32_t RandomIndex = 0;
	uint8_t PollByte = 0;
	uint32_t SearchPhase = 0;
	uint32_t BestMove = 0;
	int32_t BestScore = 0;
	uint32_t RootMove = 0;
	int32_t ResultScore = 0;
	uint8_t upload[97];
	std::unique_ptr<EngineArenas> ownArenas;
	static constexpr int kMoveArea = EngineArenas::kMoveArea;
	uint32_t *MoveArea;                // the move-list area
	int ListStart = 0, ListEnd = 0;
	std::vector<uint32_t> Line;       // mate-problem line (S1 mode 2/3), 0-terminated

	// ---- S4 state ----
	uint32_t Unproven = 0;
	int ScanSq = SCAN_NONE;

	// ---- S6 state ----
	uint32_t SortedNext[NSQ];
	uint32_t AtkRec[2][NSQ];          // .lo bits 0..15, .hi bits 16..31; record = key << 8 | code
	int32_t EvalSlot[11];
	int32_t Total1 = 0, Total2 = 0;
	uint32_t EvalMode = 0;
	uint32_t FocusSq = 0;
	int32_t FocusCtl = 0, FocusAtk = 0;
	uint8_t ExchLast[2];
	uint32_t SearchMarkA = 0, SearchMarkB = 0, SearchMarkC = 0;

	// ---- S7 state ----
	uint32_t TwinMap[2][NSQ];         // byte 0 count, byte 1 key
	uint8_t MoverLimitLast[2];
	int twinX = 0, twinS = 0;         // the twin being built and its mover
	uint8_t twinKey = 0, twinKind = 0;

	// ---- S8 state ----
	struct {
		int32_t bonus, best, adjust;
		uint32_t count;
	} PV;
	ThreatRec T[5];
	int32_t TSecond = 0;
	CandRec Q[3];
	GainRec G[5];
	int32_t threatLine = 0, threatExtra = 0;  // TopPiece/TopCapture scratch (`line`, `extra`)
	uint32_t topMode = 0, botMode = 0;
	uint32_t forkBest = 0, forkType = 0, forkSq = 0;
	CandRec fbest;                    // BottomForks' best (flag, cover, gain, type in from, sq in to)
	uint32_t rot = 0;
	uint32_t lastR = 0, lastFlag = 0;
	int32_t lastGain = 0, lastT = 0;
	uint32_t shelterBest = 0, escapeBest = 0;

	// ---- S5 state ----
	int32_t MaxDepth = 0;
	int32_t WidthA = 0, WidthB = 0, WidthC = 0;
	static constexpr int kS5Area = EngineArenas::kS5Area;
	uint32_t *S5Moves;                // S5's lists, stacked along the search path
	int32_t *S5Scores;
	int s5Top = 0;
	struct ScorePair {
		uint32_t m;
		int32_t s;
	};
	std::vector<ScorePair> sortBuf, sortTmp;
	uint32_t tsCount = 0, tsFlag = 0, tsKey = 0;  // ThreatScan scratch
	int tsOrigin = 0, tsT = 0;
	uint8_t tsP = 0;
	// PV-leaf capture (fitter): off unless SearchRootMove runs
	bool pvCapture = false;
	std::vector<LeafSnap> leafPool;
	int leafTop = 0, lastLeaf = -1;

	// ---- piece byte access (byte 0 of Board) ----
	uint8_t Pc(int c) const { return (uint8_t)Board[c]; }
	void SetPc(int c, uint8_t p) { Board[c] = (Board[c] & ~0xFFu) | p; }
	uint32_t TopMask(int c) const { return (StepAtk[c] >> 16) | ((SlideAtk[c] >> 16) & 0xFF); }
	uint32_t BottomMask(int c) const { return (StepAtk[c] | SlideAtk[c]) & 0xFFFF; }

	// ---- S1 ----
	uint32_t EngineEntry();
	uint32_t Think();
	void MateProblem();

	// ---- S2 ----
	void LoadPosition();
	void TogglePieceAttacks(int s);
	void InitAttackState();
	void InsertHead(int X, int c);
	void Unlink(int c);
	void MakeMoveSide(int X, uint32_t m, uint32_t &undo);
	void UnmakeMoveSide(int X, uint32_t m, uint32_t undo);
	void MakeMove(uint32_t m, uint32_t &undo) { MakeMoveSide(BOTTOM, m, undo); }
	void UnmakeMove(uint32_t m, uint32_t undo) { UnmakeMoveSide(BOTTOM, m, undo); }
	void MakeMoveTop(uint32_t m, uint32_t &undo) { MakeMoveSide(TOP, m, undo); }
	void UnmakeMoveTop(uint32_t m, uint32_t undo) { UnmakeMoveSide(TOP, m, undo); }
	void AnalyseChecks();
	void MarkPinnerAttacks(int t, uint8_t b, int lane);
	void CheckStatus();

	// ---- S3 ----
	int GenerateMoves(int p);
	int GenerateEvasions(int p);
	int GenPieceMoves(int c, int p);
	int GenerateDrops(int p);
	int CheckerCaptures(int p);
	int KingEvasions(int p);
	int DropInterpositions(int p);
	int MoveInterpositions(int p);
	void PollAbort();
	uint8_t BusyPoll();
	int Emit(int p, int f, int t, int pr) { MoveArea[p] = MkMove(f, t, pr); return p + 1; }
	int EmitRule(int p, int rule, int f, int t);
	int FirstNonEmpty(int c, int e) const;

	// ---- S4 ----
	uint32_t QuickSearch();
	MateResult MateAttack();
	MateResult MateAttackLast();
	int GenerateChecks(bool poll, bool pawnDrops);
	void MarkCheckSquares();
	int CheckDrops(int p, int K, bool pawnDrops);
	int BoardChecks(int p);
	int BoardCheckTarget(int p, int c, int t, int k, int j, bool slide, uint8_t disc);
	int CheckingEvasions();
	void CheckStatusTop();
	bool TopMaybeMated();
	bool TopCanCaptureChecker();
	int GenerateTopEvasions();
	int TopCaptures(int p);
	int TopKingMoves(int p);
	int TopDrops(int p, bool defended);
	int LeafInterpositions();
	int TopMoveInterpositions(int p);
	int EmitTopRule(int p, int rule, int f, int t);
	MateResult MateDefend();
	MateResult MateLeaf();
	bool ProbeDrop(uint32_t m);
	void ProbeMove(uint32_t m);
	void ProbeBody(uint32_t m);
	int SkipDropGroup(int i) const;
	bool ScanHit() const;
	bool IsTwinSkip(int i, int end, uint32_t m) const;
	void MoveNowPoll();
	uint8_t &InterposeBudget() { return Hand[TOP][7]; }
	uint8_t CheckMask(int c) const { return Lane(PinLine[c], 2); }
	uint8_t DiscLine(int c) const { return Lane(PinLine[c], 3); }
	uint8_t TopPin(int c) const { return Lane(PinLine[c], 3); }

	// ---- S5 ----
	void FlipPosition();
	void SwitchSides() { FlipPosition(); InitAttackState(); }

	// ---- S6 ----
	uint8_t SqW(int c) const { return Lane(Board[c], 1); }
	void SetSqW(int c, uint8_t v) { SetLane(Board[c], 1, v); }
	uint8_t Key(int c) const { return Lane(Board[c], 2); }
	void SetKey(int c, uint8_t v) { SetLane(Board[c], 2, v); }
	uint8_t Cnt(int c, int X) const { return Lane(Control[c], X); }
	void AddCnt(int c, int X, int d) { SetLane(Control[c], X, (uint8_t)(Lane(Control[c], X) + d)); }
	uint8_t Xc(int c, int X) const { return Lane(Control[c], 2 + X); }
	uint8_t PinClass(int c, int X) const { return Lane(PinLine[c], X == BOTTOM ? 1 : 3); }
	int32_t PieceVal(int c) const { return (int32_t)PinRay[c]; }
	uint8_t TwinCount(int X, int c) const { return Lane(TwinMap[X][c], 0); }
	int32_t Evaluate();
	int32_t EvaluateLeaf();
	void EvalPrepare();
	void SquareWeights();
	void PinScanTop();
	void PieceActivity();
	void SortPieces();
	void Push(int X, int t, uint32_t rec);
	void SetHi(int X, int t, uint32_t rec);
	int ContinueCode(uint8_t p, int e) const { return gContinue[p][e + 11]; }
	void RecordRay(int X, int c, int d, bool counting);
	void ControlMap();
	void HandComponent();
	void AttackRecords();
	static uint32_t Sub0(uint32_t x, uint32_t y) { return x >= y ? x - y : 0; }
	// S6 12 exchange value
	uint32_t Xchg(int X, int c, uint32_t nU, uint32_t nO) const
	{
		int Y = 1 - X;
		uint32_t a1 = (AtkRec[X][c] >> 8) & 0xFF, a2 = AtkRec[X][c] >> 24;
		uint32_t b1 = (AtkRec[Y][c] >> 8) & 0xFF, b2 = AtkRec[Y][c] >> 24;
		if (nU < PRM(EV_XCHG_MIN_COUNT) && nU <= nO)
			return PRM(EV_XCHG_UNATTACKED);
		if (nO < PRM(EV_XCHG_MIN_COUNT))
			return 0;
		if (nU > nO)
			return Sub0(a1, Sub0(b1, Sub0(a2, b2)));
		return Sub0(a1, Sub0(b1, a2));
	}
	uint32_t ExchangeTop(int c)
	{
		uint32_t r = Xchg(TOP, c, Cnt(c, TOP), Cnt(c, BOTTOM));
		ExchLast[TOP] = (uint8_t)r;
		return r;
	}
	uint32_t ExchangeBottom(int c)
	{
		uint32_t r = Xchg(BOTTOM, c, Cnt(c, BOTTOM), Cnt(c, TOP));
		ExchLast[BOTTOM] = (uint8_t)r;
		return r;
	}
	void ExchangeMap();
	void ExposureComponent();
	void FocusSummary();
	void MixComponents();

	// ---- S7 ----
	// S7 3 steps 1-3 on given counts and keys (the mover is removed by X's record codes at T)
	uint32_t LimitCore(int X, int T, int s, uint32_t nU, uint32_t nO, uint32_t u1, uint32_t u2, uint32_t o1,
		uint32_t o2) const
	{
		if (nO < PRM(EVT_THREAT_MIN))
			return PRM(EVT_LIMIT_UNATTACKED);
		if (nU <= PRM(EVT_LONE_MAX))
			return 0;
		uint32_t w = AtkRec[X][T];
		if ((uint32_t)s == (w & 0xFF)) {
			u1 = u2;
			u2 = PRM(EVT_REMOVED_KEY);
		} else if ((uint32_t)s == ((w >> 16) & 0xFF)) {
			u2 = PRM(EVT_REMOVED_KEY);
		}
		if (nO >= nU)
			return Sub0(o1, Sub0(u1, Sub0(o2, u2)));
		return Sub0(o1, Sub0(u1, o2));
	}
	uint32_t MoverLimit(int X, int T, int s)
	{
		int Y = 1 - X;
		uint32_t r = LimitCore(X, T, s, Cnt(T, X), Cnt(T, Y), (AtkRec[X][T] >> 8) & 0xFF, AtkRec[X][T] >> 24,
			(AtkRec[Y][T] >> 8) & 0xFF, AtkRec[Y][T] >> 24);
		MoverLimitLast[X] = (uint8_t)r;
		return r;
	}
	void Twin(int X);
	void TwinMark(int x);
	void TwinRay(int T, int j);
	bool TwinSafe(int T);
	bool TwinOpen(int T) const;
	bool TwinEnemy(int T) const;
	void TwinSlide(int j);
	void TwinQuiet(int T, int j);
	void TwinKing();
	void TwinDrops();

	// ---- S8 ----
	void ChangeControl(int c, int sign);
	void AddControl(int c) { ChangeControl(c, 1); }
	void RemoveControl(int c) { ChangeControl(c, -1); }
	uint32_t MoverLimitTopTwin(int T, int s);
	uint32_t MoverLimitBottomPromo(int T, int s, uint32_t &bonus);
	int32_t Value(int X, int c);
	void Reach(int X, int c, int t, uint32_t &acc);
	void Prey(int X, int c, int t);
	void TopThreats();
	void TopPiece(int c, int k, uint8_t v);
	void TopCapture(int c, int t, bool promote);
	void LineGuard(int t, int d);
	void RecordThreat(uint32_t gain, int32_t second, int from, int to);
	void InsertThreat(uint32_t gain, int32_t second, int from, int to);
	void TopForks();
	void BottomCandidates();
	void BottomPiece(int c, int k, uint8_t v);
	void BottomMove(int c, int t, bool promote, uint32_t flag);
	void RecordCandidate(uint32_t relief, uint32_t cover, uint32_t r, int32_t gain, uint32_t flag, int from, int to,
		int msq);
	bool BottomForks();
	void ExchangeForecast();
	ForecastSlots Forecast();
	void KingShelter();
	uint32_t ShelterSquare(int X, int s);
	void KingEscape();
	uint32_t Escape(int X, int s);

	// ---- S5 ----
	uint32_t MainSearch();
	bool RootIteration(int start, int n, int &bestIndex);
	uint32_t RandomBit();
	void SetRecaptureSquare() { SearchMarkC = (uint32_t)(130 - MvTo(MoveStack[MoveSP - 1])); }
	bool IsRecaptureLike(uint32_t m) const;
	bool ScratchShare(uint32_t m) const { return (SquareScratch[MvFrom(m)] & SquareScratch[MvTo(m)]) != 0; }
	int32_t LeafEval();
	int32_t FlippedLeafEval();
	void MoveNowCheck() { MoveNowPoll(); }
	uint32_t MateProbeCore();
	uint32_t MateProbe(int32_t k);
	uint32_t OppMateProbe(int32_t k);
	int32_t ProbeDepth(int32_t add) const;
	int32_t NoMoveScore() const;
	bool InCheck() const { return TopMask(KingSq[BOTTOM]) != 0; }
	bool GivesCheck() const { return BottomMask(KingSq[TOP]) != 0; }
	void NullMake();
	void NullUnmake();
	int S5Generate(int &n);
	int32_t SearchMove(uint32_t m, int32_t alpha, int32_t beta);
	int32_t SearchMoveExt(uint32_t m, int32_t alpha, int32_t beta);
	int32_t MoveLoop(int start, int n, int32_t alpha, int32_t beta, int alphaLeaf = -1);
	int AllocLeaf();
	void SnapLeaf(int slot, bool full);
	void LoadLeaf(const LeafSnap &s);
	// Fitter API: after a think, search root move m at `depth` with a full window and
	// return its score; *out gets the PV leaf (false: the score is a mate/no-move constant).
	// fitter: one root move to `depth` in the window (alpha, mate]; INT32_MIN = the full window
	int32_t SearchRootMove(uint32_t m, int32_t depth, LeafSnap *out, bool *haveLeaf, int32_t alpha = INT32_MIN);
	int32_t ReplayLeaf(const LeafSnap &s);  // re-runs the leaf's evaluation, returns Total1
	int32_t NodeEntry(int32_t alpha, int32_t beta);
	int32_t FullWidthNode(int32_t alpha, int32_t beta);
	int32_t HorizonNode(int32_t alpha, int32_t beta);
	int32_t PassNode(int start, int n, int32_t alpha, int32_t beta);
	int32_t Quiescence(int start, int n, int32_t alpha, int32_t beta);
	void OrderMoves(int start, int n);
	int32_t OnePly();
	void SortByScore(int start, int n);
	void SortRun(ScorePair *a, int n);
	int OrderAndPrune(int start, int n);
	int Research(int start, int n, int32_t d, int32_t count, int32_t margin);
	int Truncate(int start, int n, int32_t w);
	int KeepRecaptures(int start, int n);
	int QuietPrune(int start, int n);
	int QuiescenceFilter(int start, int n);
	bool FocusGain(uint32_t m);
	int FilterThreats(int start, int n, int32_t d);
	bool OpponentMatesAfter(uint32_t m, int32_t d);
	uint32_t TacticalScore(uint32_t m);
	uint32_t ThreatScan(int t, int origin, uint32_t key);
	void ScanTarget(int T, uint32_t g);
	uint32_t PromoGain(int T);
};

// TOP emission rules (S4 1.2)
enum TopRuleId { T_PLAIN, T_OPT, T_DEEP1, T_DEEP2 };

// Emission rules (S3 1.4)
enum EmitRuleId { R_PLAIN, R_PROMO_ONLY, R_OPT, R_DEEP2, R_DEEP1 };

} // namespace st018
