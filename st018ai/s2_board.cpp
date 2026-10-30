// S2: position state, attack words, piece lists, make/unmake, pins and check.
#include "st018ai.h"

#include <cstring>

namespace st018 {

const int D[10] = {-11, -10, -9, -1, 1, 9, 10, 11, -21, -19};

// S2 1.4 movement sets, by kind (bit j = direction j; 8, 9 = knight jumps).
#define GOLD_STEPS ((1 << J_FL) | (1 << J_F) | (1 << J_FR) | (1 << J_L) | (1 << J_R) | (1 << J_B))
#define DIAGS ((1 << J_FL) | (1 << J_FR) | (1 << J_BL) | (1 << J_BR))
#define ORTHS ((1 << J_F) | (1 << J_L) | (1 << J_R) | (1 << J_B))
const uint16_t kStepSet[16] = {
	1 << J_F,                                                        // P
	GOLD_STEPS,                                                      // +P
	0,                                                               // L
	GOLD_STEPS,                                                      // +L
	(1 << J_N1) | (1 << J_N2),                                       // N
	GOLD_STEPS,                                                      // +N
	(1 << J_FL) | (1 << J_F) | (1 << J_FR) | (1 << J_BL) | (1 << J_BR), // S
	GOLD_STEPS,                                                      // +S
	GOLD_STEPS,                                                      // G
	0,                                                               // (9: never occurs)
	0,                                                               // B
	ORTHS,                                                           // +B
	0,                                                               // R
	DIAGS,                                                           // +R
	0xFF,                                                            // K
	0,                                                               // (15: never occurs)
};
const uint8_t kSlideSet[16] = {
	0, 0, 1 << J_F, 0, 0, 0, 0, 0, 0, 0, DIAGS, DIAGS, ORTHS, ORTHS, 0, 0,
};
#undef GOLD_STEPS
#undef DIAGS
#undef ORTHS

// S6 1.1 move order (the same as S3 2.1), by kind.
#define GOLD_ORDER {6, {{J_FL, false}, {J_F, false}, {J_B, false}, {J_FR, false}, {J_L, false}, {J_R, false}}}
const MoveOrder kMoveOrder[16] = {
	{1, {{J_F, false}}},                                                                   // P
	GOLD_ORDER,                                                                            // +P
	{1, {{J_F, true}}},                                                                    // L
	GOLD_ORDER,                                                                            // +L
	{2, {{J_N1, false}, {J_N2, false}}},                                                   // N
	GOLD_ORDER,                                                                            // +N
	{5, {{J_FL, false}, {J_BR, false}, {J_F, false}, {J_FR, false}, {J_BL, false}}},       // S
	GOLD_ORDER,                                                                            // +S
	GOLD_ORDER,                                                                            // G
	{0, {}},                                                                               // 9
	{4, {{J_FL, true}, {J_BR, true}, {J_FR, true}, {J_BL, true}}},                         // B
	{8, {{J_F, false}, {J_B, false}, {J_L, false}, {J_R, false},
		{J_FL, true}, {J_BR, true}, {J_FR, true}, {J_BL, true}}},                          // +B
	{4, {{J_F, true}, {J_B, true}, {J_L, true}, {J_R, true}}},                             // R
	{8, {{J_FL, false}, {J_BR, false}, {J_FR, false}, {J_BL, false},
		{J_F, true}, {J_B, true}, {J_L, true}, {J_R, true}}},                              // +R
	{8, {{J_FL, false}, {J_F, false}, {J_FR, false}, {J_L, false},
		{J_R, false}, {J_BL, false}, {J_B, false}, {J_BR, false}}},                        // K
	{0, {}},                                                                               // 15
};
#undef GOLD_ORDER

uint8_t gContinue[256][23];

namespace {

// Precomputed from the movement sets: Continue(p, e), and S2 4's ray walks.
struct Tables {
	int walkE[8];
	uint32_t walkMask[8];
	uint32_t ownSlide[2][16];
	Tables()
	{
		static const int kWalkOrder[8] = {-11, 11, -9, 9, -10, 10, -1, 1};
		for (int i = 0; i < 8; i++) {
			int j = 0;
			while (D[j] != kWalkOrder[i])
				j++;
			walkE[i] = kWalkOrder[i];
			walkMask[i] = (1u << j) | (1u << (16 + 7 - j));
		}
		for (int X = 0; X < 2; X++)
			for (int k = 0; k < 16; k++) {
				ownSlide[X][k] = 0;
				for (int j = 0; j < 8; j++)
					if (kSlideSet[k] & (1 << j))
						ownSlide[X][k] |= 1u << Bit(X, j);
			}
		for (int p = 0; p < 256; p++) {
			int X = (p & SIDE_TOP) ? TOP : BOTTOM;
			int k = KindOf((uint8_t)p);
			for (int e = 0; e < 23; e++)
				gContinue[p][e] = 0;
			if (k == K_K)
				continue;
			for (int j = 0; j < 8; j++)
				gContinue[p][Delta(X, j) + 11] = (kSlideSet[k] & (1 << j)) ? 2 : (kStepSet[k] & (1 << j)) ? 1 : 0;
		}
	}
};
const Tables kTables;

} // namespace

Engine::Engine(const Params &params, EngineArenas *arenas) : P(params)
{
	std::memset(mem, 0, sizeof(mem));
	SquareScratch = mem;
	Board = mem + NSQ;
	PinLine = mem + 2 * NSQ;
	PinRay = mem + 3 * NSQ;
	Control = mem + 4 * NSQ;
	std::memset(StepAtk, 0, sizeof(StepAtk));
	std::memset(SlideAtk, 0, sizeof(SlideAtk));
	std::memset(Next, 0, sizeof(Next));
	std::memset(Prev, 0, sizeof(Prev));
	std::memset(Hand, 0, sizeof(Hand));
	std::memset(KingSq, 0, sizeof(KingSq));
	std::memset(PawnFile, 0, sizeof(PawnFile));
	std::memset(moveStackBuf, 0, sizeof(moveStackBuf));
	MoveStack = moveStackBuf + 2;
	std::memset(upload, 0, sizeof(upload));
	if (!arenas) {
		ownArenas.reset(new EngineArenas());
		arenas = ownArenas.get();
	}
	MoveArea = arenas->moveArea.data();
	S5Moves = arenas->s5Moves.data();
	S5Scores = arenas->s5Scores.data();
	std::memset(SortedNext, 0, sizeof(SortedNext));
	std::memset(AtkRec, 0, sizeof(AtkRec));
	std::memset(EvalSlot, 0, sizeof(EvalSlot));
	std::memset(ExchLast, 0, sizeof(ExchLast));
	std::memset(TwinMap, 0, sizeof(TwinMap));
	std::memset(MoverLimitLast, 0, sizeof(MoverLimitLast));
	std::memset(&PV, 0, sizeof(PV));
	std::memset(T, 0, sizeof(T));
	std::memset(Q, 0, sizeof(Q));
	std::memset(G, 0, sizeof(G));
	std::memset(&fbest, 0, sizeof(fbest));
}

// S2 3
void Engine::LoadPosition()
{
	EvalCount = 0;
	Scratch2 = 0;
	KingSq[BOTTOM] = KingSq[TOP] = 0;
	MoveSP = 0;
	MoveStack[-2] = MoveStack[-1] = 0;
	std::memset(PawnFile, 0, sizeof(PawnFile));
	for (int c = 0; c < NSQ; c++) {
		StepAtk[c] = 0;
		SlideAtk[c] = 0;
		SquareScratch[c] = 0;
		Board[c] = IsPadding(c) ? WALL : EMPTY;
	}
	for (int row = 0; row < 9; row++)
		for (int col = 0; col < 9; col++) {
			int c = SqCode(row, col);
			uint8_t b = upload[row * 9 + col];
			SetPc(c, b);
			if (b != 0)
				TogglePieceAttacks(c);
		}
	for (int t = 0; t < 8; t++) {
		Hand[BOTTOM][t] = upload[81 + t];
		Hand[TOP][t] = upload[89 + t];
	}
	for (int row = 0; row < 9; row++)
		for (int col = 0; col < 9; col++) {
			int c = SqCode(row, col);
			if (Pc(c) == KING_BOTTOM)
				KingSq[BOTTOM] = c;
			if (Pc(c) == KING_TOP)
				KingSq[TOP] = c;
		}
}

// S2 4
void Engine::TogglePieceAttacks(int s)
{
	uint8_t p = Pc(s);
	int X = (p & SIDE_TOP) ? TOP : BOTTOM;
	int k = KindOf(p);

	uint32_t m = SlideAtk[s] ^ kTables.ownSlide[X][k];
	for (int i = 0; m != 0 && i < 8; i++) {
		uint32_t b = m & kTables.walkMask[i];
		if (b == 0)
			continue;
		int e = kTables.walkE[i];
		int t = s;
		do {
			t += e;
			SlideAtk[t] ^= b;
		} while (Pc(t) == EMPTY);
	}

	for (int j = 0; j < 10; j++)
		if (kStepSet[k] & (1 << j))
			StepAtk[s + Delta(X, j)] ^= 1u << Bit(X, j);

	if (k == K_P)
		PawnFile[X][s % 10] ^= 1;
}

// S2 2.3
void Engine::InsertHead(int X, int c)
{
	int sx = X;  // sentinel code = side index (0 BOTTOM, 1 TOP)
	int h = Next[sx];
	Next[sx] = c;
	Prev[h] = c;
	Next[c] = h;
	Prev[c] = sx;
}

void Engine::Unlink(int c)
{
	int n = Next[c], p = Prev[c];
	Next[p] = n;
	Prev[n] = p;
}

// S2 6
void Engine::InitAttackState()
{
	Scratch0 = Scratch1 = 0;
	for (int c = 0; c < NSQ; c++)
		Next[c] = Prev[c] = 0;
	Next[1] = Prev[1] = 1;
	for (int row = 0; row < 9; row++)
		for (int col = 0; col < 9; col++) {
			int c = SqCode(row, col);
			uint8_t p = Pc(c);
			if (p == EMPTY)
				continue;
			InsertHead((p & SIDE_BOTTOM) ? BOTTOM : TOP, c);
		}
}

// S2 5.2 / 5.4
void Engine::MakeMoveSide(int X, uint32_t m, uint32_t &undo)
{
	DepthLeft -= 1;
	MoveStack[MoveSP] = m;
	MoveSP += 1;
	int from = MvFrom(m), to = MvTo(m);
	LastMoveWasPawnDrop = (from == 0) ? 1 : 0;
	uint8_t sideBit = X == BOTTOM ? SIDE_BOTTOM : SIDE_TOP;
	uint8_t kingByte = X == BOTTOM ? KING_BOTTOM : KING_TOP;

	if (from < 8) {
		Hand[X][from] -= 1;
		SetPc(to, (uint8_t)(sideBit | from << 2));
		TogglePieceAttacks(to);
		InsertHead(X, to);
		return;  // no undo value for drops
	}
	TogglePieceAttacks(from);
	Unlink(from);
	uint8_t moved = Pc(from);
	SetPc(from, EMPTY);
	uint8_t newp = moved | (MvPromo(m) ? 0x02 : 0);
	uint8_t cap = Pc(to);
	if (cap != EMPTY) {
		TogglePieceAttacks(to);
		Unlink(to);
		Hand[X][(cap >> 2) & 7] += 1;
	}
	SetPc(to, newp);
	if (moved == kingByte)
		KingSq[X] = to;
	undo = (uint32_t)moved | (uint32_t)cap << 8;
	TogglePieceAttacks(to);
	InsertHead(X, to);
}

// S2 5.3 / 5.4
void Engine::UnmakeMoveSide(int X, uint32_t m, uint32_t undo)
{
	DepthLeft += 1;
	MoveSP -= 1;
	int from = MvFrom(m), to = MvTo(m);
	uint8_t kingByte = X == BOTTOM ? KING_BOTTOM : KING_TOP;

	if (from < 8) {
		Hand[X][from] += 1;
		TogglePieceAttacks(to);
		Unlink(to);
		SetPc(to, EMPTY);
		return;
	}
	TogglePieceAttacks(to);
	Unlink(to);
	uint8_t cap = (undo >> 8) & 0xFF;
	SetPc(to, cap);
	if (cap != 0) {
		TogglePieceAttacks(to);
		InsertHead(1 - X, to);
		Hand[X][(cap >> 2) & 7] -= 1;
	}
	uint8_t orig = undo & 0xFF;
	SetPc(from, orig);
	if (orig == kingByte)
		KingSq[X] = from;
	TogglePieceAttacks(from);
	InsertHead(X, from);
}

// S2 7
void Engine::AnalyseChecks()
{
	for (int c = 0; c < NSQ; c++) {
		PinLine[c] = 0;
		PinRay[c] = 0;
	}
	int K = KingSq[BOTTOM];
	if (K == 0)
		return;
	if (K == 130)
		return;  // absent king after a flip: no pin (S2 7 quirk)
	for (int j = 0; j < 8; j++) {
		int d = D[j];
		int s = K + d;
		while (Pc(s) == EMPTY)
			s += d;
		if (Pc(s) & WALL)
			continue;
		if (!(SlideAtk[s] & (1u << (16 + j))))
			continue;
		SetLane(PinLine[s], 1, LineClass(j));
		SetLane(PinRay[s], 1, (uint8_t)(1 << j));
		int t = s + d;
		while (Pc(t) == EMPTY)
			t += d;
		MarkPinnerAttacks(t, (uint8_t)(1 << j), 0);
	}
}

// Marks the pinner's attacks into PinRay lane `lane` (b0: S2, b2: S6 PinScanTop).
void Engine::MarkPinnerAttacks(int t, uint8_t b, int lane)
{
	static const int kOrth[4] = {10, 1, -1, -10};
	static const int kDiag[4] = {11, 9, -9, -11};
	int k = KindOf(Pc(t));
	const int *rays;
	if (k == K_PB) {
		for (int e : kOrth)
			OrLane(PinRay[t + e], lane, b);
		rays = kDiag;
	} else if (k == K_B) {
		rays = kDiag;
	} else if (k == K_PR) {
		for (int e : kDiag)
			OrLane(PinRay[t + e], lane, b);
		rays = kOrth;
	} else if (k == K_R) {
		rays = kOrth;
	} else {
		return;
	}
	for (int i = 0; i < 4; i++) {
		int e = rays[i];
		int u = t;
		do {
			u += e;
			OrLane(PinRay[u], lane, b);
		} while (Pc(u) == EMPTY);
	}
}

// S2 8
void Engine::CheckStatus()
{
	CheckerSq = 0;
	CheckStep = 0;
	int K = KingSq[BOTTOM];
	uint32_t a = TopMask(K);
	if (a == 0)
		return;
	if (a & (a - 1)) {
		CheckerSq = -1;
		return;
	}
	int j = Ctz32(a);
	int off = j < 8 ? D[j] : (j == 8 ? -21 : -19);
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

} // namespace st018
