// S5: the main search (negamax alpha-beta with iterative deepening), its ordering, filters and probes.
#include "st018ai.h"

#include <cstring>

namespace st018 {

namespace {

inline uint8_t SwapSide(uint8_t p) { return (p & 0x60) ? (uint8_t)(p ^ 0x60) : p; }
inline uint32_t Ror16(uint32_t x) { return (x >> 16) | (x << 16); }
// Wrapping 32-bit arithmetic (S5 1.2)
inline int32_t Neg(int32_t x) { return (int32_t)(0u - (uint32_t)x); }
inline int32_t Add(int32_t a, int32_t b) { return (int32_t)((uint32_t)a + (uint32_t)b); }
inline int32_t Sub(int32_t a, int32_t b) { return (int32_t)((uint32_t)a - (uint32_t)b); }

// ThreatScan target lists (S5 9.2): delta, slide, test (0 Pl, 1 U, 2 W)
struct TsStep {
	int8_t e;
	bool slide;
	uint8_t test;
};
struct TsList {
	int n;
	TsStep s[8];
};
constexpr uint8_t PL = 0, UP = 1, DN = 2;
#define TS_GOLD {6, {{-11, false, PL}, {-10, false, PL}, {10, false, PL}, {-9, false, PL}, {-1, false, PL}, \
	{1, false, PL}}}
const TsList kTsTargets[16] = {
	{1, {{-10, false, UP}}},                                                                   // P
	TS_GOLD,                                                                                   // +P
	{1, {{-10, true, UP}}},                                                                    // L
	TS_GOLD,                                                                                   // +L
	{2, {{-21, false, UP}, {-19, false, UP}}},                                                 // N
	TS_GOLD,                                                                                   // +N
	{5, {{-11, false, UP}, {11, false, DN}, {-10, false, UP}, {-9, false, UP}, {9, false, DN}}}, // S
	TS_GOLD,                                                                                   // +S
	TS_GOLD,                                                                                   // G
	{0, {}},                                                                                   // 9
	{4, {{-11, true, UP}, {11, true, DN}, {-9, true, UP}, {9, true, DN}}},                     // B
	{8, {{-10, false, PL}, {-1, false, PL}, {1, false, PL}, {10, false, PL},
		{-11, true, PL}, {11, true, PL}, {-9, true, PL}, {9, true, PL}}},                       // +B
	{4, {{-10, true, UP}, {10, true, DN}, {-1, true, UP}, {1, true, DN}}},                     // R
	{8, {{-11, false, PL}, {-9, false, PL}, {9, false, PL}, {11, false, PL},
		{-10, true, PL}, {10, true, PL}, {-1, true, PL}, {1, true, PL}}},                       // +R
	{0, {}},                                                                                   // K (special)
	{0, {}},                                                                                   // 15
};
#undef TS_GOLD

} // namespace

// ---------------------------------------------------------------------------
// 3.2 FlipPosition
// ---------------------------------------------------------------------------
void Engine::FlipPosition()
{
	for (int c = 21; c <= 65; c++) {
		if (IsPadding(c))
			continue;
		int c2 = 130 - c;
		uint8_t a = Pc(c), b = Pc(c2);
		uint32_t sa = StepAtk[c], sb = StepAtk[c2];
		uint32_t la = SlideAtk[c], lb = SlideAtk[c2];
		SetPc(c, SwapSide(b));
		SetPc(c2, SwapSide(a));
		StepAtk[c] = Ror16(sb);
		StepAtk[c2] = Ror16(sa);
		SlideAtk[c] = Ror16(lb);
		SlideAtk[c2] = Ror16(la);
	}
	for (int t = 0; t < 8; t++) {
		uint8_t h = Hand[BOTTOM][t];
		Hand[BOTTOM][t] = Hand[TOP][t];
		Hand[TOP][t] = h;
	}
	int kb = KingSq[BOTTOM], kt = KingSq[TOP];
	KingSq[BOTTOM] = 130 - kt;
	KingSq[TOP] = 130 - kb;
	uint8_t pb[12], pt[12];
	for (int f = 0; f < 12; f++) {
		pb[f] = PawnFile[BOTTOM][f];
		pt[f] = PawnFile[TOP][f];
	}
	for (int f = 1; f <= 9; f++) {
		PawnFile[BOTTOM][f] = pt[10 - f];
		PawnFile[TOP][10 - f] = pb[f];
	}
}

// ---------------------------------------------------------------------------
// 3. Primitives
// ---------------------------------------------------------------------------
uint32_t Engine::RandomBit()
{
	if (trace) {
		trace->randomCount++;
		if (!trace->light)
			trace->randoms.push_back(RandomIndex);
	}
	uint32_t b = PRM(SR_RANDOM_BITS[RandomIndex & 0x3FFF]);
	RandomIndex = (RandomIndex + 1) & ~0x4000u;
	return b;
}

void Engine::NullMake()
{
	LastMoveWasPawnDrop = 0;
	DepthLeft -= 1;
	MoveStack[MoveSP] = 0;
	MoveSP += 1;
}

void Engine::NullUnmake()
{
	DepthLeft += 1;
	MoveSP -= 1;
}

bool Engine::IsRecaptureLike(uint32_t m) const
{
	uint32_t R = SearchMarkC;
	uint32_t to = (uint32_t)MvTo(m);
	return to == R || (to == R + 10 && (m & 0xFF) == 0);
}

int32_t Engine::LeafEval()
{
	MoveNowCheck();
	return Evaluate();
}

int32_t Engine::FlippedLeafEval()
{
	SwitchSides();
	int32_t v = LeafEval();
	SwitchSides();
	return Neg(v);
}

uint32_t Engine::MateProbeCore()
{
	InterposeBudget() = PRM(SR_MATE_PROBE_BUDGET);
	ListStart = 0;
	MateResult r = MateAttack();
	return r.v != 0 ? r.m : 0;
}

uint32_t Engine::MateProbe(int32_t k)
{
	int32_t saved = DepthLeft;
	DepthLeft = k;
	uint32_t r = MateProbeCore();
	DepthLeft = saved;
	return r;
}

uint32_t Engine::OppMateProbe(int32_t k)
{
	int32_t saved = DepthLeft;
	DepthLeft = k;
	SwitchSides();
	uint32_t r = MateProbeCore();
	SwitchSides();
	DepthLeft = saved;
	return r;
}

int32_t Engine::ProbeDepth(int32_t add) const
{
	int32_t v = Add(Add(DepthLeft, DepthLeft), add);
	return v < PRM(SR_PROBE_CAP) ? v : PRM(SR_PROBE_CAP);
}

int32_t Engine::NoMoveScore() const
{
	return LastMoveWasPawnDrop != 0 ? PRM(SR_MATE_SCORE) : Neg(PRM(SR_MATE_SCORE));
}

// Generates at the top of S5's list stack; returns the list's start.
int Engine::S5Generate(int &n)
{
	int start = s5Top;
	ListStart = 0;
	ListEnd = GenerateMoves(0);
	n = ListEnd;
	std::memcpy(S5Moves + start, MoveArea, sizeof(uint32_t) * n);
	s5Top = start + n;
	return start;
}

// ---------------------------------------------------------------------------
// 4. MainSearch, 5. RootIteration
// ---------------------------------------------------------------------------
uint32_t Engine::MainSearch()
{
	s5Top = 0;
	try {
		Evaluate();
		BestMove = 0;
		int L = Level < 0 ? 0 : Level > 10 ? 10 : Level;
		MaxDepth = PRM(SR_MAX_DEPTH[L]);
		DepthLeft = MaxDepth;
		WidthA = PRM(SR_WIDTH_A[L]);
		WidthB = PRM(SR_WIDTH_B[L]);
		WidthC = PRM(SR_WIDTH_C[L]);

		// First pass: only random bits, list order and evaluation state survive it.
		int n;
		int start = S5Generate(n);
		n = QuietPrune(start, n);
		if (n != 0) {
			OrderMoves(start, n);
			BestMove = S5Moves[start];
			BestScore = PRM(SR_SCORE_ORDERED);
		}
		s5Top = start;

		// Second pass
		start = S5Generate(n);
		OrderMoves(start, n);
		BestMove = S5Moves[start];
		BestScore = PRM(SR_SCORE_ORDERED);
		n = OrderAndPrune(start, n);
		if (n == 0)
			return BestMove;
		BestMove = S5Moves[start];
		BestScore = PRM(SR_SCORE_LIST);
		if (n == 1)
			return BestMove;
		s5Top = start + n;
		if (trace && trace->wantRoot)
			trace->rootList.assign(S5Moves + start, S5Moves + start + n);

		// Iterative deepening
		DepthLeft = MaxDepth < PRM(SR_FIRST_DEPTH) ? MaxDepth : PRM(SR_FIRST_DEPTH);
		for (;;) {
			int bestIndex;
			if (!RootIteration(start, n, bestIndex))
				break;  // the root mate probe ended the search
			if (trace)
				trace->iterations.push_back({DepthLeft, EncodeMove(BestMove), BestScore});
			if (bestIndex < 0)
				break;
			uint32_t m = S5Moves[start + bestIndex];
			std::memmove(S5Moves + start + 1, S5Moves + start, sizeof(uint32_t) * bestIndex);
			S5Moves[start] = m;
			DepthLeft += 1;
			if (DepthLeft > MaxDepth)
				break;
		}
	} catch (const MoveNowExit &) {
		// move-now exit: everything in progress is abandoned
	}
	s5Top = 0;
	return BestMove;
}

// Returns false when the root mate probe ends MainSearch.
bool Engine::RootIteration(int start, int n, int &bestIndex)
{
	int idx = DepthLeft + 3;
	idx = idx < 0 ? 0 : idx > 8 ? 8 : idx;
	uint32_t m = MateProbe(PRM(SR_ROOT_PROBE_DEPTH[idx]));
	if (m != 0) {
		BestMove = m;
		BestScore = PRM(SR_SCORE_ROOT_MATE);
		return false;
	}
	int32_t alpha = Neg(PRM(SR_MATE_SCORE)), beta = PRM(SR_MATE_SCORE);
	bestIndex = -1;
	for (int i = 0; i < n; i++) {
		uint32_t mv = S5Moves[start + i];
		RootMove = mv;
		int32_t v = SearchMove(mv, alpha, beta);
		if (v > alpha) {
			alpha = v;
			BestScore = v;
			bestIndex = i;
			BestMove = mv;
			if (v >= beta)
				break;
		}
	}
	return true;
}

// ---------------------------------------------------------------------------
// 6. The tree
// ---------------------------------------------------------------------------
int32_t Engine::SearchMove(uint32_t m, int32_t alpha, int32_t beta)
{
	uint32_t undo = 0;
	MakeMove(m, undo);
	SwitchSides();
	int32_t v = NodeEntry(Neg(beta), Neg(alpha));
	SwitchSides();
	UnmakeMove(m, undo);
	if (pvCapture && lastLeaf >= 0) {
		leafPool[lastLeaf].sign = -leafPool[lastLeaf].sign;
		leafPool[lastLeaf].offset = Neg(leafPool[lastLeaf].offset);
	}
	return Neg(v);
}

int32_t Engine::SearchMoveExt(uint32_t m, int32_t alpha, int32_t beta)
{
	SetRecaptureSquare();
	if ((uint32_t)MvTo(m) == SearchMarkC) {
		DepthLeft += 1;
		int32_t v = SearchMove(m, alpha, beta);
		DepthLeft -= 1;
		return v;
	}
	return SearchMove(m, alpha, beta);
}

int32_t Engine::MoveLoop(int start, int n, int32_t alpha, int32_t beta, int alphaLeaf)
{
	int mark = leafTop, slot = -1, best = alphaLeaf;
	if (pvCapture)
		slot = AllocLeaf();
	for (int i = 0; i < n; i++) {
		int32_t v = SearchMoveExt(S5Moves[start + i], alpha, beta);
		if (v > alpha) {
			alpha = v;
			if (pvCapture) {
				best = lastLeaf >= 0 ? slot : -1;
				if (best >= 0)
					leafPool[slot] = leafPool[lastLeaf];
			}
			if (v >= beta)
				break;
		}
	}
	if (pvCapture) {
		leafTop = mark;
		lastLeaf = best;
	}
	return alpha;
}

int32_t Engine::NodeEntry(int32_t alpha, int32_t beta)
{
	if (DepthLeft >= 0 && MateProbe(ProbeDepth(PRM(SR_PROBE_ADD_NODE))) != 0) {
		lastLeaf = -1;
		return PRM(SR_MATE_SCORE);
	}
	if (DepthLeft > 0)
		return FullWidthNode(alpha, beta);
	return HorizonNode(alpha, beta);
}

int32_t Engine::FullWidthNode(int32_t alpha, int32_t beta)
{
	int n;
	int start = S5Generate(n);
	int32_t r;
	if (n == 0) {
		r = NoMoveScore();
		lastLeaf = -1;
	} else {
		n = OrderAndPrune(start, n);
		r = MoveLoop(start, n, alpha, beta);
	}
	s5Top = start;
	return r;
}

int32_t Engine::HorizonNode(int32_t alpha, int32_t beta)
{
	bool evasion = InCheck();
	if (!evasion) {
		if (MateProbe(PRM(SR_HORIZON_MATE_DEPTH)) != 0) {
			lastLeaf = -1;
			return PRM(SR_MATE_SCORE);
		}
		if (DepthLeft < 0) {
			int n;
			int start = S5Generate(n);
			lastLeaf = -1;
			int32_t r = n == 0 ? NoMoveScore() : Quiescence(start, n, alpha, beta);
			s5Top = start;
			return r;
		}
		if (OppMateProbe(PRM(SR_HORIZON_THREAT_DEPTH)) != 0) {
			evasion = true;
		} else {
			int n;
			int start = S5Generate(n);
			int32_t r;
			if (n == 0) {
				r = NoMoveScore();
				lastLeaf = -1;
			} else {
				n = QuietPrune(start, n);
				OrderMoves(start, n);
				n = Truncate(start, n, WidthA);
				r = PassNode(start, n, alpha, beta);
			}
			s5Top = start;
			return r;
		}
	}
	// Evasion / threat node
	int n;
	int start = S5Generate(n);
	int32_t r;
	if (n == 0) {
		r = NoMoveScore();
		lastLeaf = -1;
	} else {
		if (DepthLeft >= 0) {
			n = FilterThreats(start, n, PRM(SR_EVASION_THREAT_DEPTH[0]));
			OrderMoves(start, n);
			n = Truncate(start, n, WidthA);
		} else {
			n = FilterThreats(start, n, PRM(SR_EVASION_THREAT_DEPTH[1]));
			OrderMoves(start, n);
			n = Truncate(start, n, WidthB);
		}
		r = MoveLoop(start, n, alpha, beta);
	}
	s5Top = start;
	return r;
}

int32_t Engine::PassNode(int start, int n, int32_t alpha, int32_t beta)
{
	int mark = leafTop, slot = -1, best = -1;
	if (pvCapture)
		slot = AllocLeaf();
	auto take = [&]() {
		if (!pvCapture)
			return;
		best = lastLeaf >= 0 ? slot : -1;
		if (best >= 0)
			leafPool[slot] = leafPool[lastLeaf];
	};
	auto done = [&]() {
		if (pvCapture) {
			leafTop = mark;
			lastLeaf = best;
		}
	};
	for (int i = 0; i < n; i++) {
		int32_t v = SearchMoveExt(S5Moves[start + i], alpha, beta);
		if (v > alpha) {
			alpha = v;
			take();
			if (v >= beta) {
				done();
				return alpha;
			}
		}
	}
	NullMake();
	SwitchSides();
	int32_t v = HorizonNode(Sub(PRM(SR_PASS_BONUS), beta), Sub(PRM(SR_PASS_BONUS), alpha));
	SwitchSides();
	NullUnmake();
	v = Sub(PRM(SR_PASS_BONUS), v);
	if (pvCapture && lastLeaf >= 0) {
		leafPool[lastLeaf].sign = -leafPool[lastLeaf].sign;
		leafPool[lastLeaf].offset = Sub(PRM(SR_PASS_BONUS), leafPool[lastLeaf].offset);
	}
	if (v > alpha) {
		alpha = v;
		take();
	}
	done();
	return alpha;
}

int32_t Engine::Quiescence(int start, int n, int32_t alpha, int32_t beta)
{
	SearchMarkB = 0;
	SearchMarkA = 0;
	FocusSq = 0;
	if (DepthLeft > PRM(SR_DEEP_QS))
		LeafEval();
	n = QuiescenceFilter(start, n);
	int mark = leafTop, slot = -1;
	if (pvCapture)
		slot = AllocLeaf();
	if (n == 0) {
		if (pvCapture)
			SnapLeaf(slot, true);
		int32_t v = LeafEval();
		if (pvCapture) {
			leafPool[slot].value = v;
			leafTop = mark;
			lastLeaf = slot;
		}
		return v;
	}
	if (SearchMarkA >= 8 && Pc((int)SearchMarkB) == EMPTY)
		SearchMarkB = 0;
	if (pvCapture)
		SnapLeaf(slot, false);
	int32_t v = EvaluateLeaf();
	int aLeaf = -1;
	if (pvCapture)
		leafPool[slot].value = v;
	if (v > alpha) {
		alpha = v;
		aLeaf = slot;
		if (v >= beta) {
			if (pvCapture) {
				leafTop = mark;
				lastLeaf = slot;
			}
			return alpha;
		}
	}
	OrderMoves(start, n);
	n = Truncate(start, n, WidthC);
	int32_t r = MoveLoop(start, n, alpha, beta, aLeaf);
	if (pvCapture)
		leafTop = mark;
	return r;
}

// ---------------------------------------------------------------------------
// 7. Ordering and pruning
// ---------------------------------------------------------------------------
void Engine::OrderMoves(int start, int n)
{
	if (n == 0 || DepthLeft <= PRM(SR_DEEP_QS))
		return;
	for (int i = 0; i < n; i++) {
		uint32_t m = S5Moves[start + i];
		uint32_t undo = 0;
		MakeMove(m, undo);
		SwitchSides();
		int32_t w = OnePly();
		SwitchSides();
		UnmakeMove(m, undo);
		S5Scores[start + i] = Add((int32_t)RandomBit(), Neg(w));
	}
	SortByScore(start, n);
}

int32_t Engine::OnePly()
{
	int32_t alpha = Neg(PRM(SR_MATE_SCORE)), beta = PRM(SR_MATE_SCORE);
	if (!InCheck())
		return LeafEval();
	int n;
	int start = S5Generate(n);
	int32_t r;
	if (n == 0) {
		r = NoMoveScore();
	} else {
		for (int i = 0; i < n; i++) {
			uint32_t m = S5Moves[start + i];
			uint32_t undo = 0;
			MakeMove(m, undo);
			int32_t v = FlippedLeafEval();
			UnmakeMove(m, undo);
			if (v > alpha) {
				alpha = v;
				if (v >= beta)
					break;
			}
		}
		r = alpha;
	}
	s5Top = start;
	return r;
}

// 7.2: insertion runs (equal scores: later input first) and merges (ties keep the current side).
void Engine::SortRun(ScorePair *a, int n)
{
	if (n <= PRM(SR_SORT_RUN) || n <= 1) {
		int len = 0;
		ScorePair *out = sortTmp.data();
		for (int i = 0; i < n; i++) {
			ScorePair x = a[i];
			int pos = 0;
			while (pos < len && out[pos].s > x.s)
				pos++;
			std::memmove(out + pos + 1, out + pos, sizeof(ScorePair) * (len - pos));
			out[pos] = x;
			len++;
		}
		std::memcpy(a, out, sizeof(ScorePair) * n);
		return;
	}
	int h = n >> 1;
	ScorePair *A = a, *B = a + (n - h);
	int na = n - h, nb = h;
	SortRun(A, na);
	SortRun(B, nb);
	ScorePair *out = sortTmp.data();
	int ia = 0, ib = 0, k = 0;
	bool curB = B[0].s >= A[0].s;
	for (;;) {
		if (curB) {
			out[k++] = B[ib++];
			if (ib == nb) {
				while (ia < na)
					out[k++] = A[ia++];
				break;
			}
			if (B[ib].s < A[ia].s)
				curB = false;
		} else {
			out[k++] = A[ia++];
			if (ia == na) {
				while (ib < nb)
					out[k++] = B[ib++];
				break;
			}
			if (A[ia].s < B[ib].s)
				curB = true;
		}
	}
	std::memcpy(a, out, sizeof(ScorePair) * n);
}

void Engine::SortByScore(int start, int n)
{
	if ((int)sortBuf.size() < n) {
		sortBuf.resize(n);
		sortTmp.resize(n);
	}
	for (int i = 0; i < n; i++)
		sortBuf[i] = {S5Moves[start + i], S5Scores[start + i]};
	SortRun(sortBuf.data(), n);
	for (int i = 0; i < n; i++) {
		S5Moves[start + i] = sortBuf[i].m;
		S5Scores[start + i] = sortBuf[i].s;
	}
}

int Engine::OrderAndPrune(int start, int n)
{
	if (n == 0)
		return 0;
	if (InCheck() || OppMateProbe(ProbeDepth(PRM(SR_PROBE_ADD_THREAT))) != 0)
		n = FilterThreats(start, n, ProbeDepth(PRM(SR_PROBE_ADD_THREAT)));
	if (n == 0)
		return 0;
	OrderMoves(start, n);
	if (DepthLeft <= PRM(SR_ORDER_SHALLOW_MAX))
		return Truncate(start, n, PRM(SR_WIDTH_SHALLOW));
	n = Truncate(start, n, PRM(SR_WIDTH_DEEP));
	int b = DepthLeft <= PRM(SR_RESEARCH_BAND_MAX[0]) ? 0 : DepthLeft <= PRM(SR_RESEARCH_BAND_MAX[1]) ? 1 : 2;
	for (int p = 0; p < 2; p++)
		n = Research(start, n, PRM(SR_RESEARCH_DEPTH[b][p]), PRM(SR_RESEARCH_COUNT[b][p]), PRM(SR_RESEARCH_MARGIN[b][p]));
	return n;
}

int Engine::Research(int start, int n, int32_t d, int32_t count, int32_t margin)
{
	if (n == 0)
		return 0;
	int top = s5Top;
	s5Top = start + n;
	int32_t saved = DepthLeft;
	DepthLeft = d;
	for (int i = 0; i < n; i++)
		S5Scores[start + i] = SearchMoveExt(S5Moves[start + i], Neg(PRM(SR_MATE_SCORE)), PRM(SR_MATE_SCORE));
	DepthLeft = saved;
	s5Top = top;
	SortByScore(start, n);
	int32_t limit = Sub(S5Scores[start], margin);
	int k = 0;
	while (k < n && k < count && S5Scores[start + k] >= limit)
		k++;
	return k;
}

int Engine::Truncate(int start, int n, int32_t w)
{
	if (DepthLeft <= PRM(SR_DEEP_QS) || n <= w)
		return n;
	SetRecaptureSquare();
	int k = w < 0 ? 0 : w;
	for (int i = k; i < n; i++)
		if (IsRecaptureLike(S5Moves[start + i]))
			S5Moves[start + k++] = S5Moves[start + i];
	return k;
}

int Engine::KeepRecaptures(int start, int n)
{
	if (n == 0)
		return 0;
	SetRecaptureSquare();
	int k = 0;
	for (int i = 0; i < n; i++)
		if (IsRecaptureLike(S5Moves[start + i]))
			S5Moves[start + k++] = S5Moves[start + i];
	return k;
}

int Engine::QuietPrune(int start, int n)
{
	if (n == 0)
		return 0;
	EvalPrepare();
	SetRecaptureSquare();
	int k = 0;
	for (int i = 0; i < n; i++) {
		uint32_t m = S5Moves[start + i];
		if (IsRecaptureLike(m) || ScratchShare(m) || TacticalScore(m) >= PRM(SR_QUIET_KEEP_MIN))
			S5Moves[start + k++] = m;
	}
	return k;
}

// ---------------------------------------------------------------------------
// 8. Filters
// ---------------------------------------------------------------------------
int Engine::QuiescenceFilter(int start, int n)
{
	if (DepthLeft <= PRM(SR_DEEP_QS))
		return KeepRecaptures(start, n);
	if (n == 0)
		return 0;
	SetRecaptureSquare();
	int k = 0;
	for (int i = 0; i < n; i++) {
		uint32_t m = S5Moves[start + i];
		bool keep;
		uint32_t from = (uint32_t)MvFrom(m);
		if (IsRecaptureLike(m)) {
			keep = true;
		} else if ((uint32_t)MvTo(m) == SearchMarkB && (SearchMarkA >= 8 || (m & 0xFF) == SearchMarkA)) {
			keep = true;
		} else if (SearchMarkA >= 8 && from == SearchMarkA) {
			keep = true;
		} else if (FocusGain(m)) {
			keep = true;
		} else {
			bool tested = true;
			if (from >= 8) {
				uint8_t p = Pc((int)from);
				if (p != 0x40 && p != 0x54 && p != 0x56 && p != 0x58 && p != 0x5A) {
					uint32_t undo = 0;
					MakeMove(m, undo);
					bool g = GivesCheck();
					UnmakeMove(m, undo);
					tested = g;
				}
			}
			keep = tested && TacticalScore(m) >= PRM(SR_QS_KEEP_MIN);
		}
		if (keep)
			S5Moves[start + k++] = m;
	}
	return k;
}

bool Engine::FocusGain(uint32_t m)
{
	if (FocusSq == 0)
		return false;
	uint32_t undo = 0;
	MakeMove(m, undo);
	int F = (int)FocusSq;
	int32_t v = Popcount32(BottomMask(F)) - Popcount32(TopMask(F));
	UnmakeMove(m, undo);
	return v > FocusAtk;
}

int Engine::FilterThreats(int start, int n, int32_t d)
{
	int k = 0;
	for (int i = 0; i < n; i++) {
		uint32_t m = S5Moves[start + i];
		if (!OpponentMatesAfter(m, d))
			S5Moves[start + k++] = m;
	}
	return k;
}

bool Engine::OpponentMatesAfter(uint32_t m, int32_t d)
{
	uint32_t undo = 0;
	MakeMove(m, undo);
	bool r = GivesCheck() ? false : OppMateProbe(d) != 0;
	UnmakeMove(m, undo);
	return r;
}

// ---------------------------------------------------------------------------
// 9. Tactical score
// ---------------------------------------------------------------------------
uint32_t Engine::TacticalScore(uint32_t m)
{
	int f = MvFrom(m), t = MvTo(m);
	bool board = f >= 8;
	if (board) {
		RemoveControl(f);
		if (Pc(t) & SIDE_TOP)
			AddCnt(t, TOP, -(int)PRM(SR_CAPTURED_SELF));
	}
	uint32_t undo = 0;
	MakeMove(m, undo);
	uint32_t moverKey;
	if (board) {
		moverKey = Key(f);
		SetKey(f, 0);
	} else {
		moverKey = PRM(SR_DROP_KEY[f]);
	}
	uint32_t r = ThreatScan(t, f, moverKey);
	if (board)
		SetKey(f, (uint8_t)moverKey);
	UnmakeMove(m, undo);
	if (board) {
		AddControl(f);
		if (Pc(t) & SIDE_TOP)
			AddCnt(t, TOP, PRM(SR_CAPTURED_SELF));
		uint32_t s = SlideAtk[f] & 0xFF;
		if (s != 0 && (s & (s - 1)) == 0) {
			int d = D[Ctz32(s)];
			int u = f + d;
			while (Pc(u) == EMPTY)
				u += d;
			if (Pc(u) & SIDE_TOP)
				r += 1;
		} else if (s != 0) {
			r += 1;
		}
		if (f < 51 && Pc(f + 10) == SIDE_BOTTOM)
			r += 1;
	}
	if (Pc(t) != EMPTY)
		r += 1;
	return r;
}

uint32_t Engine::PromoGain(int T)
{
	int k = KindOf(tsP);
	int32_t a = PRM(EV_PST[KindIndex(k + 1)][Row(T)][T % 10 - 1]);
	int32_t b = PRM(EV_PST[KindIndex(k)][Row(tsT)][tsT % 10 - 1]);
	if ((uint32_t)a < (uint32_t)b)
		return 0;
	return ((uint32_t)a - (uint32_t)b) >> 5;
}

// 9.3 S5.Target
void Engine::ScanTarget(int T, uint32_t g)
{
	uint32_t L = MoverLimit(BOTTOM, T, tsOrigin);
	uint32_t k = Key(T);
	if (k + g == 0)
		return;
	if ((int32_t)(k + L) <= (int32_t)tsKey)
		return;
	if (tsP == SIDE_BOTTOM || Pc(T) != EMPTY) {
		tsCount += 1;
		if (Pc(T) == KING_TOP) {
			tsCount += 1;
			return;
		}
		if (Lane(SquareScratch[T], 3) == 0) {
			if (g == 0)
				return;
			if (L <= tsKey)
				return;
		}
		if (k > tsKey) {
			tsCount += 1;
			return;
		}
		if (TwinCount(TOP, T) != 0)
			return;
		tsCount += 1;
		return;
	}
	tsFlag = 1;
}

uint32_t Engine::ThreatScan(int t, int origin, uint32_t key)
{
	tsCount = 0;
	tsFlag = 0;
	tsT = t;
	tsOrigin = origin;
	tsKey = key;
	tsP = Pc(t);
	AddControl(t);
	uint32_t x = ExchangeTop(t);
	uint32_t result = 0;
	bool done = false;
	if (FocusSq != 0 && key < x + T[0].gain) {
		int F = (int)FocusSq;
		int32_t ctl = (int32_t)Cnt(F, BOTTOM) - (int32_t)Cnt(F, TOP);
		int32_t atk = Popcount32(BottomMask(F)) - Popcount32(TopMask(F));
		if (ctl > FocusCtl || atk > FocusAtk) {
			result = PRM(SR_TS_FOCUS_SCORE);
			done = true;
		}
	}
	if (!done && tsP != 0x40 && tsP != 0x42 && key >= x + PRM(SR_TS_KEY_MARGIN)) {
		result = 0;
		done = true;
	}
	if (!done) {
		int k = KindOf(tsP);
		auto test = [&](int T, uint8_t kind) {
			uint32_t g = 0;
			if (kind == UP)
				g = T >= 51 ? 0 : PromoGain(T);
			else if (kind == DN)
				g = t >= 51 ? 0 : PromoGain(T);
			ScanTarget(T, g);
		};
		if (k == K_K) {
			for (int j = 0; j < 8; j++) {
				if (SlideAtk[t] & (1u << (16 + 7 - j)))
					continue;
				int T = t + D[j];
				if (((Pc(T) & 0xC0) | ((SlideAtk[T] >> 16) & 0xFF)) == 0)
					test(T, PL);
			}
		} else {
			const TsList &tl = kTsTargets[k];
			for (int i = 0; i < tl.n; i++) {
				const TsStep &ts = tl.s[i];
				int T = t + ts.e;
				if (!ts.slide) {
					if ((Pc(T) & 0xC0) == 0)
						test(T, ts.test);
					continue;
				}
				while (Pc(T) == EMPTY) {
					test(T, ts.test);
					T += ts.e;
				}
				if (Pc(T) & SIDE_TOP)
					test(T, ts.test);
			}
		}
		result = tsCount * PRM(SR_TS_HIT_WEIGHT) + tsFlag;
	}
	RemoveControl(t);
	return result;
}

// ---------------------------------------------------------------------------
// PV-leaf capture (fitter instrumentation)
// ---------------------------------------------------------------------------
int Engine::AllocLeaf()
{
	if ((int)leafPool.size() <= leafTop)
		leafPool.resize(leafTop + 16);
	return leafTop++;
}

void Engine::SnapLeaf(int slot, bool full)
{
	LeafSnap &l = leafPool[slot];
	l.full = full;
	l.sign = 1;
	l.offset = 0;
	l.value = 0;
	for (int c = 0; c < NSQ; c++)
		l.board[c] = Pc(c);
	std::memcpy(l.step, StepAtk, sizeof(l.step));
	std::memcpy(l.slide, SlideAtk, sizeof(l.slide));
	std::memcpy(l.next, Next, sizeof(l.next));
	std::memcpy(l.prev, Prev, sizeof(l.prev));
	std::memcpy(l.hand, Hand, sizeof(l.hand));
	l.king[0] = KingSq[0];
	l.king[1] = KingSq[1];
	std::memcpy(l.pawnFile, PawnFile, sizeof(l.pawnFile));
	l.markA = SearchMarkA;
	l.markB = SearchMarkB;
	l.markC = SearchMarkC;
	l.focus = FocusSq;
}

void Engine::LoadLeaf(const LeafSnap &l)
{
	for (int c = 0; c < NSQ; c++)
		SetPc(c, l.board[c]);
	std::memcpy(StepAtk, l.step, sizeof(l.step));
	std::memcpy(SlideAtk, l.slide, sizeof(l.slide));
	std::memcpy(Next, l.next, sizeof(l.next));
	std::memcpy(Prev, l.prev, sizeof(l.prev));
	std::memcpy(Hand, l.hand, sizeof(l.hand));
	KingSq[0] = l.king[0];
	KingSq[1] = l.king[1];
	std::memcpy(PawnFile, l.pawnFile, sizeof(l.pawnFile));
	SearchMarkA = l.markA;
	SearchMarkB = l.markB;
	SearchMarkC = l.markC;
	FocusSq = l.focus;
}

int32_t Engine::ReplayLeaf(const LeafSnap &l)
{
	LoadLeaf(l);
	return l.full ? Evaluate() : EvaluateLeaf();
}

int32_t Engine::SearchRootMove(uint32_t m, int32_t depth, LeafSnap *out, bool *haveLeaf, int32_t alpha)
{
	pvCapture = true;
	leafTop = 0;
	lastLeaf = -1;
	s5Top = 0;
	DepthLeft = depth;
	int32_t v = SearchMove(m, alpha == INT32_MIN ? Neg(PRM(SR_MATE_SCORE)) : alpha, PRM(SR_MATE_SCORE));
	*haveLeaf = lastLeaf >= 0;
	if (lastLeaf >= 0 && out)
		*out = leafPool[lastLeaf];
	pvCapture = false;
	return v;
}

} // namespace st018
