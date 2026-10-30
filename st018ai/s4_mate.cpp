// S4: the mate search (QuickSearch), its generators, the defender, probes and the leaf test.
#include "st018ai.h"

namespace st018 {

namespace {

struct DirStep {
	int8_t j;
	bool slide;
};

struct DirList {
	int n;
	DirStep s[8];
};


#define GOLD_DIRS {6, {{J_FL, STEP}, {J_F, STEP}, {J_B, STEP}, {J_FR, STEP}, {J_L, STEP}, {J_R, STEP}}}
// S4 4.4 move orders by kind (BOTTOM's frame)
const DirList kCheckMoves[16] = {
	{1, {{J_F, STEP}}},                                                            // P
	GOLD_DIRS,                                                                     // +P
	{1, {{J_F, SLIDE}}},                                                           // L
	GOLD_DIRS,                                                                     // +L
	{2, {{J_N1, STEP}, {J_N2, STEP}}},                                             // N
	GOLD_DIRS,                                                                     // +N
	{5, {{J_FL, STEP}, {J_BR, STEP}, {J_F, STEP}, {J_FR, STEP}, {J_BL, STEP}}},    // S
	GOLD_DIRS,                                                                     // +S
	GOLD_DIRS,                                                                     // G
	{0, {}},                                                                       // 9
	{4, {{J_FL, SLIDE}, {J_BR, SLIDE}, {J_FR, SLIDE}, {J_BL, SLIDE}}},             // B
	{8, {{J_F, STEP}, {J_B, STEP}, {J_L, STEP}, {J_R, STEP},
		{J_FL, SLIDE}, {J_BR, SLIDE}, {J_FR, SLIDE}, {J_BL, SLIDE}}},               // +B
	{4, {{J_F, SLIDE}, {J_B, SLIDE}, {J_L, SLIDE}, {J_R, SLIDE}}},                 // R
	{8, {{J_FL, STEP}, {J_BR, STEP}, {J_FR, STEP}, {J_BL, STEP},
		{J_F, SLIDE}, {J_B, SLIDE}, {J_L, SLIDE}, {J_R, SLIDE}}},                   // +R
	{8, {{J_FL, STEP}, {J_F, STEP}, {J_FR, STEP}, {J_L, STEP},
		{J_R, STEP}, {J_BL, STEP}, {J_B, STEP}, {J_BR, STEP}}},                     // K
	{0, {}},                                                                       // 15
};
#undef GOLD_DIRS

// TOP's moves as absolute code deltas (S4 6.2 / 6.6)
struct TopStep {
	int8_t e;
	bool slide;
	uint8_t rule;
};

struct TopList {
	int n;
	TopStep s[8];
};

#define TGOLD {6, {{11, STEP, T_PLAIN}, {10, STEP, T_PLAIN}, {9, STEP, T_PLAIN}, {1, STEP, T_PLAIN}, \
	{-1, STEP, T_PLAIN}, {-10, STEP, T_PLAIN}}}
const TopList kMateTopMoves[16] = {
	{1, {{10, STEP, T_DEEP1}}},                                                                    // P
	TGOLD,                                                                                         // +P
	{1, {{10, SLIDE, T_DEEP1}}},                                                                   // L
	TGOLD,                                                                                         // +L
	{2, {{21, STEP, T_DEEP2}, {19, STEP, T_DEEP2}}},                                               // N
	TGOLD,                                                                                         // +N
	{5, {{11, STEP, T_OPT}, {10, STEP, T_OPT}, {9, STEP, T_OPT}, {-9, STEP, T_OPT}, {-11, STEP, T_OPT}}}, // S
	TGOLD,                                                                                         // +S
	TGOLD,                                                                                         // G
	{0, {}},                                                                                       // 9
	{4, {{11, SLIDE, T_OPT}, {9, SLIDE, T_OPT}, {-9, SLIDE, T_OPT}, {-11, SLIDE, T_OPT}}},         // B
	{8, {{11, SLIDE, T_PLAIN}, {9, SLIDE, T_PLAIN}, {-9, SLIDE, T_PLAIN}, {-11, SLIDE, T_PLAIN},
		{10, STEP, T_PLAIN}, {1, STEP, T_PLAIN}, {-1, STEP, T_PLAIN}, {-10, STEP, T_PLAIN}}},       // +B
	{4, {{10, SLIDE, T_OPT}, {1, SLIDE, T_OPT}, {-1, SLIDE, T_OPT}, {-10, SLIDE, T_OPT}}},         // R
	{8, {{10, SLIDE, T_PLAIN}, {1, SLIDE, T_PLAIN}, {-1, SLIDE, T_PLAIN}, {-10, SLIDE, T_PLAIN},
		{11, STEP, T_PLAIN}, {9, STEP, T_PLAIN}, {-9, STEP, T_PLAIN}, {-11, STEP, T_PLAIN}}},       // +R
	{0, {}},                                                                                       // K (skipped)
	{0, {}},                                                                                       // 15
};
#undef TGOLD

inline bool InTopZone(int c) { return c >= 81; }

int BottomBitFor(int e)
{
	int j = 0;
	while (D[j] != e)
		j++;
	return j;
}

} // namespace

// ---------------------------------------------------------------------------
// 2. QuickSearch
// ---------------------------------------------------------------------------
uint32_t Engine::QuickSearch()
{
	int32_t maxd = DepthLeft;
	DepthLeft = 1;
	InterposeBudget() = PRM(QS_INTERPOSE_LIMIT);
	for (;;) {
		MateResult r = MateAttack();
		if (r.v != 0) {
			DepthLeft = maxd;
			return r.m;
		}
		DepthLeft += 2;
		if (DepthLeft > maxd) {
			DepthLeft = maxd;
			return 0;
		}
	}
}

// 10.1
void Engine::MoveNowPoll()
{
	if (BestMove == 0)
		return;
	if (BusyPoll() == 2)
		throw MoveNowExit();
}

// 3.1 step 4.3 (twin skip test, after the unmake)
bool Engine::IsTwinSkip(int i, int end, uint32_t m) const
{
	if (i + 1 >= end)
		return false;
	uint32_t n = MoveArea[i + 1];
	if ((n | 0x80) != m)
		return false;
	uint8_t p = Pc(MvFrom(n));
	return p == 0x40 || p == 0x54 || p == 0x58;
}

// ---------------------------------------------------------------------------
// 3. The attacker
// ---------------------------------------------------------------------------
MateResult Engine::MateAttack()
{
	if (DepthLeft <= 1)
		return MateAttackLast();
	MoveNowPoll();
	Unproven = 0;
	int start = ListStart;
	int end = GenerateChecks(true, true);
	for (int i = start; i < end; i++) {
		uint32_t m = MoveArea[i];
		uint32_t undo = 0;
		MakeMove(m, undo);
		uint32_t saved = Unproven;
		ListStart = end;
		MateResult r = MateDefend();
		ListStart = start;
		ListEnd = end;
		uint32_t child = Unproven;
		Unproven = saved | child;
		UnmakeMove(m, undo);
		if (r.v != 0) {
			ListEnd = i;
			return {r.v, m};
		}
		if (child == 0 && IsTwinSkip(i, end, m))
			i++;
	}
	ListEnd = end;
	return {0, 0};
}

MateResult Engine::MateAttackLast()
{
	Unproven = 0;
	int start = ListStart;
	int end = GenerateChecks(false, false);
	for (int i = start; i < end; i++) {
		uint32_t m = MoveArea[i];
		uint32_t undo = 0;
		MakeMove(m, undo);
		uint32_t saved = Unproven;
		ListStart = end;
		MateResult r = MateLeaf();
		ListStart = start;
		ListEnd = end;
		Unproven = saved | Unproven;
		UnmakeMove(m, undo);
		if (r.v != 0)
			return {r.v, m};
		if (IsTwinSkip(i, end, m))
			i++;
	}
	ListEnd = end;
	return {0, 0};
}

// ---------------------------------------------------------------------------
// 4. Checking moves for BOTTOM
// ---------------------------------------------------------------------------
int Engine::GenerateChecks(bool poll, bool pawnDrops)
{
	if (poll)
		PollAbort();
	AnalyseChecks();
	MarkCheckSquares();
	CheckStatus();
	if (CheckerSq != 0)
		return CheckingEvasions();
	int K = KingSq[TOP];
	int p = ListStart;
	if (K != 130)  // a kingless TOP is out of scope (S4 4.1); avoid walking off the board
		p = CheckDrops(p, K, pawnDrops);
	p = BoardChecks(p);
	ListEnd = p;
	return p;
}

// 4.2
void Engine::MarkCheckSquares()
{
	struct Ray {
		int e;
		uint8_t set, cls;
		int bit;
	};
	static const Ray kRays[8] = {
		{11, TS_B, LINE_DIAG_A, 0}, {10, TS_L | TS_R, LINE_FILE, 1}, {9, TS_B, LINE_DIAG_B, 2},
		{1, TS_R, LINE_RANK, 3}, {-1, TS_R, LINE_RANK, 4}, {-9, TS_B, LINE_DIAG_B, 5},
		{-10, TS_R, LINE_FILE, 6}, {-11, TS_B, LINE_DIAG_A, 7},
	};
	int K = KingSq[TOP];
	if (K == 0 || K == 130)
		return;
	for (const Ray &r : kRays) {
		int t = K;
		do {
			t += r.e;
			SetLane(PinLine[t], 2, r.set);
		} while (Pc(t) == EMPTY);
		if (!(Pc(t) & WALL) && (SlideAtk[t] & (1u << r.bit)))
			SetLane(PinLine[t], 3, r.cls);
	}
	SetLane(PinLine[K + 21], 2, TS_N);
	SetLane(PinLine[K + 19], 2, TS_N);
	SetLane(PinLine[K + 10], 2, TS_P | TS_L | TS_S | TS_G | TS_R);
	SetLane(PinLine[K + 11], 2, TS_S | TS_G | TS_B);
	SetLane(PinLine[K + 9], 2, TS_S | TS_G | TS_B);
	SetLane(PinLine[K + 1], 2, TS_G | TS_R);
	SetLane(PinLine[K - 1], 2, TS_G | TS_R);
	SetLane(PinLine[K - 10], 2, TS_G | TS_R);
	SetLane(PinLine[K - 9], 2, TS_S | TS_B);
	SetLane(PinLine[K - 11], 2, TS_S | TS_B);
}

// 4.3
int Engine::CheckDrops(int p, int K, bool pawnDrops)
{
	const uint8_t *H = Hand[BOTTOM];
	auto drop = [&](int type, int s) {
		if (Pc(s) == EMPTY)
			p = Emit(p, type, s, 0);
	};
	auto rayDrops = [&](int type, int e) {
		for (int s = K + e; Pc(s) == EMPTY; s += e)
			p = Emit(p, type, s, 0);
	};
	if (H[2]) {
		drop(2, K + 21);
		drop(2, K + 19);
	}
	if (pawnDrops && H[0] && PawnFile[BOTTOM][K % 10] == 0)
		drop(0, K + 10);
	if (H[3])
		for (int e : {10, 11, 9, -9, -11})
			drop(3, K + e);
	if (H[4])
		for (int e : {10, 11, 9, 1, -1, -10})
			drop(4, K + e);
	if (H[6])
		for (int e : {10, 1, -1, -10})
			rayDrops(6, e);
	if (H[5])
		for (int e : {11, 9, -9, -11})
			rayDrops(5, e);
	if (H[1])
		rayDrops(1, 10);
	return p;
}

// 4.4
int Engine::BoardChecks(int p)
{
	for (int c = Next[0]; c >= 21; c = Next[c]) {
		int k = KindOf(Pc(c));
		uint8_t w = Lane(PinLine[c], 1);
		uint8_t v = DiscLine(c);
		if (k == K_K && (v == 0 || w != 0))
			continue;
		const DirList &dl = kCheckMoves[k];
		for (int i = 0; i < dl.n; i++) {
			int j = dl.s[i].j;
			if (w != 0 && !OnLine(j, w))
				continue;
			int e = D[j];
			if (!dl.s[i].slide) {
				int t = c + e;
				if (Available(Pc(t)))
					p = BoardCheckTarget(p, c, t, k, j, false, v);
				continue;
			}
			int t = c + e;
			while (Pc(t) == EMPTY) {
				p = BoardCheckTarget(p, c, t, k, j, true, v);
				t += e;
			}
			if (Pc(t) & SIDE_TOP)
				p = BoardCheckTarget(p, c, t, k, j, true, v);
		}
	}
	return p;
}

// 4.4.1 / 4.4.2: emissions at one visited target (promotion first)
int Engine::BoardCheckTarget(int p, int c, int t, int k, int j, bool slide, uint8_t disc)
{
	uint8_t m = CheckMask(t);
	bool zoneT = InZone(t);
	bool canPro = InZone(c) || InZone(t);
	bool pro = false, plain = false;
	auto has = [&](uint8_t s) { return (m & s) != 0; };

	bool offline = disc != 0 && (j >= 8 || LineClass(j) != disc);
	if (disc != 0 && offline) {
		switch (k) {
		case K_P: case K_L:
			pro = zoneT;
			plain = Row(t) >= 1;
			break;
		case K_N:
			pro = zoneT;
			plain = Row(t) >= 2;
			break;
		case K_S: case K_B: case K_R:
			pro = canPro;
			plain = true;
			break;
		case K_K:
			plain = TopMask(t) == 0;
			break;
		case 9: case 15:
			break;
		default:  // gold-like, +B, +R
			plain = true;
			break;
		}
	} else if (disc != 0 && (k == K_L || k == K_K)) {
		// on-line lance or king of a discoverer: no moves
	} else if (disc != 0 && (k == K_B || k == K_R)) {
		pro = canPro;
		plain = true;
	} else if (disc != 0 && slide && (k == K_PB || k == K_PR)) {
		plain = true;
	} else {
		switch (k) {
		case K_P:
			pro = has(TS_G) && zoneT;
			plain = has(TS_G) && has(TS_P);
			break;
		case K_L:
			pro = has(TS_G) && zoneT;
			plain = Pc(t) != EMPTY && has(TS_L);
			break;
		case K_N:
			pro = has(TS_G) && zoneT;
			plain = has(TS_N);
			break;
		case K_S:
			pro = has(TS_G) && canPro;
			plain = has(TS_S);
			break;
		case K_PP: case K_PL: case K_PN: case K_PS: case K_G:
			plain = has(TS_G);
			break;
		case K_B:
			pro = canPro && has(TS_S | TS_G | TS_B);
			plain = has(TS_B);
			break;
		case K_PB:
			plain = has(TS_G | TS_B);
			break;
		case K_R:
			pro = canPro && has(TS_S | TS_G | TS_R);
			plain = has(TS_R);
			break;
		case K_PR:
			plain = has(TS_S | TS_R);
			break;
		default:
			break;
		}
	}
	if (pro)
		p = Emit(p, c, t, 1);
	if (plain)
		p = Emit(p, c, t, 0);
	return p;
}

// 4.6
int Engine::CheckingEvasions()
{
	int start = ListStart;
	int end = GenerateEvasions(start);
	int n = start;
	for (int i = start; i < end; i++) {
		uint32_t m = MoveArea[i];
		uint32_t undo = 0;
		MakeMove(m, undo);
		bool keep = BottomMask(KingSq[TOP]) != 0;
		UnmakeMove(m, undo);
		if (keep)
			MoveArea[n++] = m;
	}
	ListEnd = n;
	return n;
}

// ---------------------------------------------------------------------------
// 5. TOP's king
// ---------------------------------------------------------------------------
void Engine::CheckStatusTop()
{
	CheckerSq = 0;
	CheckStep = 0;
	int K = KingSq[TOP];
	uint32_t a = BottomMask(K);
	if (a == 0)
		return;
	if (a & (a - 1)) {
		CheckerSq = -1;
		return;
	}
	int j = Ctz32(a);
	int off = j < 8 ? -D[j] : (j == 8 ? 21 : 19);
	int s = K + off;
	if (Pc(s) != EMPTY) {
		CheckerSq = s;
		return;
	}
	CheckStep = -off;
	do
		s += off;
	while (Pc(s) == EMPTY);
	CheckerSq = s;
}

// 5.3
bool Engine::TopMaybeMated()
{
	static const int kEsc[8][2] = {{11, 7}, {10, 6}, {9, 5}, {1, 4}, {-1, 3}, {-9, 2}, {-10, 1}, {-11, 0}};
	int K = KingSq[TOP];
	if (K == 0)
		return false;
	ScanSq = SCAN_NONE;
	if (BottomMask(K) == 0)
		return false;
	for (const auto &eb : kEsc) {
		int e = eb[0];
		if (SlideAtk[K] & (1u << eb[1]))
			continue;
		if (Pc(K + e) & 0xA0)
			continue;
		if (BottomMask(K + e) == 0)
			return false;
	}
	CheckStatusTop();
	int C = CheckerSq;
	if (C == -1)
		return true;
	uint32_t d = TopMask(C) & ~BottomMask(K);
	if (d == 0)
		return true;
	PinScanTop();
	return !TopCanCaptureChecker();
}

// 5.4
bool Engine::TopCanCaptureChecker()
{
	int C = CheckerSq, K = KingSq[TOP];
	uint32_t d = TopMask(C) & ~BottomMask(K);
	if ((d & (1u << 8)) && TopPin(C - 21) == 0)
		return true;
	if ((d & (1u << 9)) && TopPin(C - 19) == 0)
		return true;
	for (int j = 0; j < 8; j++) {
		if (!(d & (1u << j)))
			continue;
		int a = C + D[j];
		while (Pc(a) == EMPTY)
			a += D[j];
		ScanSq = a;
		if (TopPin(a) == 0)
			return true;
	}
	return false;
}

// ---------------------------------------------------------------------------
// 6. The defender
// ---------------------------------------------------------------------------
int Engine::EmitTopRule(int p, int rule, int f, int t)
{
	switch (rule) {
	case T_PLAIN:
		return Emit(p, f, t, 0);
	case T_OPT:
		if (InTopZone(f) || InTopZone(t))
			p = Emit(p, f, t, 1);
		return Emit(p, f, t, 0);
	case T_DEEP1:
		if (t >= 81)
			p = Emit(p, f, t, 1);
		if (t < 101)
			p = Emit(p, f, t, 0);
		return p;
	case T_DEEP2:
		if (t >= 81)
			p = Emit(p, f, t, 1);
		if (t < 91)
			p = Emit(p, f, t, 0);
		return p;
	}
	return p;
}

// 6.1
int Engine::GenerateTopEvasions()
{
	PollAbort();
	PinScanTop();
	CheckStatusTop();
	int p = ListStart;
	if (CheckerSq == -1) {
		p = TopKingMoves(p);
	} else if (CheckStep == 0) {
		p = TopCaptures(p);
		p = TopKingMoves(p);
	} else {
		p = TopCaptures(p);
		p = TopDrops(p, true);
		p = TopKingMoves(p);
		p = TopDrops(p, false);
		p = TopMoveInterpositions(p);
	}
	ListEnd = p;
	return p;
}

// 6.2
int Engine::TopCaptures(int p)
{
	int K = KingSq[TOP], C = CheckerSq;
	if ((TopMask(C) & ~BottomMask(K)) == 0)
		return p;
	for (int c = Next[1]; c >= 21; c = Next[c]) {
		if (TopPin(c) != 0)
			continue;
		int k = KindOf(Pc(c));
		if (k == K_K)
			continue;
		const TopList &tl = kMateTopMoves[k];
		for (int i = 0; i < tl.n; i++) {
			const TopStep &ts = tl.s[i];
			int t = ts.slide ? FirstNonEmpty(c, ts.e) : c + ts.e;
			if (t == C) {
				p = EmitTopRule(p, ts.rule, c, C);
				break;
			}
		}
	}
	return p;
}

// 6.3
int Engine::TopKingMoves(int p)
{
	static const int kOrder[8] = {11, 9, 10, 1, -1, -9, -11, -10};
	int K = KingSq[TOP], C = CheckerSq;
	if (IsPadding(K))
		return p;  // no TOP king: out of scope
	auto ray = [&](int e) { return (SlideAtk[K] & (1u << BottomBitFor(e))) != 0; };
	for (int e : kOrder)
		if (K + e == C && !ray(e) && BottomMask(K + e) == 0)
			p = Emit(p, K, K + e, 0);
	for (int e : kOrder)
		if (K + e != C && (Pc(K + e) & 0xA0) == 0 && !ray(e) && BottomMask(K + e) == 0)
			p = Emit(p, K, K + e, 0);
	ScanSq = K - 10;
	return p;
}

// 6.4
int Engine::TopDrops(int p, bool which)
{
	int K = KingSq[TOP], st = CheckStep;
	uint32_t mK = BottomMask(K);
	const uint8_t *H = Hand[TOP];
	for (int s = K - st; Pc(s) == EMPTY; s -= st) {
		bool defended = (TopMask(s) & ~mK) != 0;
		if (defended != which)
			continue;
		if (s < 101) {
			if (PawnFile[TOP][s % 10] == 0 && H[0])
				p = Emit(p, 0, s, 0);
			if (H[1])
				p = Emit(p, 1, s, 0);
			if (s < 91 && H[2])
				p = Emit(p, 2, s, 0);
		}
		for (int t = 3; t < 7; t++)
			if (H[t])
				p = Emit(p, t, s, 0);
	}
	return p;
}

// 6.5
int Engine::LeafInterpositions()
{
	int p = ListStart;
	p = TopDrops(p, true);
	p = TopDrops(p, false);
	p = TopMoveInterpositions(p);
	ListEnd = p;
	return p;
}

// 6.6
int Engine::TopMoveInterpositions(int p)
{
	int K = KingSq[TOP], st = CheckStep;
	for (int c = 0; c < NSQ; c++)
		SquareScratch[c] = 0;
	int s = K - st;
	SquareScratch[s] = 1;
	for (s -= st; Pc(s) == EMPTY; s -= st)
		SquareScratch[s] = 1;

	for (int c = Next[1]; c >= 21; c = Next[c]) {
		if (TopPin(c) != 0)
			continue;
		int k = KindOf(Pc(c));
		if (k == K_K)
			continue;
		const TopList &tl = kMateTopMoves[k];
		for (int i = 0; i < tl.n; i++) {
			const TopStep &ts = tl.s[i];
			if (!ts.slide) {
				if (SquareScratch[c + ts.e] != 0) {
					ScanSq = c + ts.e;
					p = EmitTopRule(p, ts.rule, c, c + ts.e);
				}
				continue;
			}
			for (int t = c + ts.e;; t += ts.e) {
				ScanSq = t;
				if (SquareScratch[t] != 0) {
					p = EmitTopRule(p, ts.rule, c, t);
					break;
				}
				if (Pc(t) != EMPTY)
					break;
			}
		}
	}
	return p;
}

// 6.7 quirk: the king-move test reads a byte located by ScanSq
bool Engine::ScanHit() const
{
	if (ScanSq == SCAN_NONE)
		return false;
	return (uint8_t)mem[NSQ + 4 * ScanSq] == KING_TOP;  // Board, PinLine, PinRay, Control in a row
}

// 6.7
MateResult Engine::MateDefend()
{
	if (DepthLeft <= 0)
		return MateLeaf();
	Unproven = 0;
	int start = ListStart;
	int end = GenerateTopEvasions();
	if (end == start) {
		if (LastMoveWasPawnDrop == 0)
			return {PRM(QS_VAL_NO_EVASION), 0};
		Unproven = 1;
		return {0, 0};
	}
	uint32_t best = PRM(QS_VAL_START), reply = 0;
	int i = start;
	while (i < end) {
		uint32_t m = MoveArea[i];
		uint32_t prev = i > start ? MoveArea[i - 1] : 0;
		if (MvFrom(m) < 8) {
			bool sameGroup = MvFrom(prev) < 8 && (prev >> 8) == (m >> 8);
			if (!sameGroup) {
				ListStart = end;
				bool play = ProbeDrop(m);
				ListStart = start;
				ListEnd = end;
				if (!play) {
					i = SkipDropGroup(i);
					continue;
				}
			}
		} else if (Pc(MvTo(m)) == EMPTY && !ScanHit()) {
			ListStart = end;
			ProbeMove(m);
			ListStart = start;
			ListEnd = end;
		}
		uint32_t undo = 0;
		MakeMoveTop(m, undo);
		ListStart = end;
		MateResult r = MateAttack();
		ListStart = start;
		ListEnd = end;
		UnmakeMoveTop(m, undo);
		if (r.v == 0)
			return {0, reply};
		if (r.v < best) {
			best = r.v;
			reply = m;
		}
		i++;
	}
	return {best, reply};
}

// ---------------------------------------------------------------------------
// 7. Probes
// ---------------------------------------------------------------------------
bool Engine::ProbeDrop(uint32_t m)
{
	if (InterposeBudget() == 0)
		return false;
	uint32_t v = (uint32_t)MvTo(m) << 8 | 7;
	uint32_t undo = 0;
	MakeMoveTop(v, undo);
	DepthLeft += 2;
	ProbeBody(m);
	DepthLeft -= 2;
	UnmakeMoveTop(v, undo);
	return true;
}

void Engine::ProbeMove(uint32_t m)
{
	uint32_t undo = 0;
	MakeMoveTop(m, undo);
	DepthLeft += 2;
	ProbeBody(m);
	DepthLeft -= 2;
	UnmakeMoveTop(m, undo);
}

// 7.3
void Engine::ProbeBody(uint32_t m)
{
	Unproven = 0;
	int start = ListStart;
	int end = GenerateChecks(true, true);
	int q = MvTo(m);
	int n = start;
	for (int i = start; i < end; i++)
		if (MvTo(MoveArea[i]) == q)
			MoveArea[n++] = MoveArea[i];
	end = n;
	ListEnd = end;
	int t = (Pc(q) >> 2) & 7;
	int i = start;
	while (i < end) {
		uint32_t x = MoveArea[i];
		uint32_t undo = 0;
		MakeMove(x, undo);
		Hand[BOTTOM][t] -= 1;
		Hand[BOTTOM][7] += 1;
		uint32_t saved = Unproven;
		ListStart = end;
		MateDefend();
		ListStart = start;
		ListEnd = end;
		Unproven = saved | Unproven;
		Hand[BOTTOM][t] += 1;
		int h = Hand[BOTTOM][7];
		Hand[BOTTOM][7] -= 1;
		UnmakeMove(x, undo);
		if (h - 1 != 0)
			return;
		if (t != 0) {
			i++;
			continue;
		}
		if (IsTwinSkip(i, end, x))
			i++;
		i++;
	}
}

// 7.5
int Engine::SkipDropGroup(int i) const
{
	uint32_t g = MoveArea[i] & ~7u;
	int j = i + 1;
	while (j < kMoveArea && (MoveArea[j] & ~7u) == g)
		j++;
	return j;
}

// ---------------------------------------------------------------------------
// 8. The last ply
// ---------------------------------------------------------------------------
MateResult Engine::MateLeaf()
{
	Unproven = 0;
	if (!TopMaybeMated())
		return {0, 0};
	if (CheckStep != 0) {
		int start = ListStart;
		int end = LeafInterpositions();
		int i = start;
		while (i < end) {
			uint32_t m = MoveArea[i];
			if (MvFrom(m) < 8) {
				ListStart = end;
				bool play = ProbeDrop(m);
				ListStart = start;
				ListEnd = end;
				if (play)
					return {0, 0};
				i = SkipDropGroup(i);
			} else {
				ListStart = end;
				ProbeMove(m);
				ListStart = start;
				ListEnd = end;
				return {0, 0};
			}
		}
	}
	if (LastMoveWasPawnDrop == 0) {
		bool any = false;
		for (int t = 0; t < 8; t++)
			if (Hand[BOTTOM][t] != 0)
				any = true;
		return {any ? PRM(QS_VAL_HAND) : PRM(QS_VAL_EMPTY_HAND), 0};
	}
	Unproven = 1;
	return {0, 0};
}

} // namespace st018
