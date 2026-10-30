// S6: the evaluation pipeline, its shared state, the core components and MixComponents.
#include "st018ai.h"

namespace st018 {

// ---------------------------------------------------------------------------
// 3. Entry points
// ---------------------------------------------------------------------------
int32_t Engine::Evaluate()
{
	SearchMarkA = SearchMarkB = SearchMarkC = 0;
	FocusSq = 0;
	if (trace)
		trace->evalCount++;
	if (evalBudget && ++budgetUsed > evalBudget)
		PollByte = 1;  // the next PollAbort ends the request (fitter guard)
	int32_t v = EvaluateLeaf();
	if (trace && !trace->haveEval) {
		trace->haveEval = true;
		for (int i = 0; i < 11; i++)
			trace->evalSlots[i] = EvalSlot[i];
		trace->evalTotal1 = Total1;
		trace->evalTotal2 = Total2;
	}
	return v;
}

int32_t Engine::EvaluateLeaf()
{
	EvalMode = 0;
	EvalCount += 1;
	for (int i = 0; i < 11; i++)
		EvalSlot[i] = 0;
	SquareWeights();
	AnalyseChecks();
	PinScanTop();
	CheckStatus();
	PieceActivity();
	SortPieces();
	ControlMap();
	HandComponent();
	SortPieces();
	AttackRecords();
	ExchangeMap();
	Twin(BOTTOM);
	Twin(TOP);
	ExposureComponent();
	TopThreats();
	BottomCandidates();
	ExchangeForecast();
	KingShelter();
	KingEscape();
	FocusSummary();
	MixComponents();
	return Total1;
}

void Engine::EvalPrepare()
{
	SearchMarkA = SearchMarkB = SearchMarkC = 0;
	FocusSq = 0;
	EvalMode = 1;
	SquareWeights();
	AnalyseChecks();
	PinScanTop();
	PieceActivity();
	SortPieces();
	ControlMap();
	HandComponent();
	SortPieces();
	AttackRecords();
	ExchangeMap();
	Twin(BOTTOM);
	Twin(TOP);
	TopThreats();
	BottomCandidates();
	FocusSummary();
}

// ---------------------------------------------------------------------------
// 4. Square weights and king zones
// ---------------------------------------------------------------------------
void Engine::SquareWeights()
{
	// Zone entries: delta and "requires" delta (BOTTOM's frame), S6 4's table.
	static const int kZone[18][2] = {
		{0, 0}, {-11, 0}, {-10, 0}, {-9, 0}, {-1, 0}, {1, 0}, {9, 0}, {10, 0}, {11, 0},
		{-21, -11}, {-20, -10}, {-19, -9}, {-12, -11}, {-8, -9}, {-22, -11}, {-18, -9}, {-2, -1}, {2, 1},
	};
	for (int c = 0; c < NSQ; c++)
		SquareScratch[c] = 0;
	for (int c = 0; c < NSQ; c++)
		SetSqW(c, IsPadding(c) ? 0 : PRM(EV_SQ_BASE[Row(c)][c % 10 - 1]));
	for (int X = BOTTOM; X <= TOP; X++) {
		int K = KingSq[X];
		// No king: centre 0; negative codes alias SquareScratch through the chip layout.
		int z = IsPadding(K) ? 0 : PRM(EV_KZ_CENTRE[Row(K)][K % 10 - 1]);
		int sgn = X == BOTTOM ? 1 : -1;
		for (int i = 0; i < 18; i++) {
			int t = z + sgn * kZone[i][0];
			if (Pc(t) & WALL)
				continue;
			if (i >= 9 && (Pc(z + sgn * kZone[i][1]) & WALL))
				continue;
			if (SqW(t) < PRM(EV_KZ_LIMIT[i]))
				SetSqW(t, (uint8_t)(((uint32_t)SqW(t) + PRM(EV_KZ_ADD[i])) >> 2));
		}
	}
}

// ---------------------------------------------------------------------------
// 5. Pins against TOP's king (lanes PinLine.b3, PinRay.b2/b3)
// ---------------------------------------------------------------------------
void Engine::PinScanTop()
{
	for (int c = 0; c < NSQ; c++) {
		PinLine[c] = 0;
		PinRay[c] = 0;
	}
	int K = KingSq[TOP];
	if (K == 0 || K == 130)
		return;
	for (int j = 0; j < 8; j++) {
		int d = -D[j];
		int s = K + d;
		while (Pc(s) == EMPTY)
			s += d;
		if (Pc(s) & WALL)
			continue;
		if (!(SlideAtk[s] & (1u << j)))
			continue;
		SetLane(PinLine[s], 3, LineClass(j));
		SetLane(PinRay[s], 3, (uint8_t)(1 << j));
		int t = s + d;
		while (Pc(t) == EMPTY)
			t += d;
		MarkPinnerAttacks(t, (uint8_t)(1 << j), 2);
	}
}

// ---------------------------------------------------------------------------
// 6. Piece activity keys
// ---------------------------------------------------------------------------
void Engine::PieceActivity()
{
	for (int c = 0; c < NSQ; c++)
		SetKey(c, 0);
	for (int X = BOTTOM; X <= TOP; X++) {
		uint8_t sideBit = X == BOTTOM ? SIDE_BOTTOM : SIDE_TOP;
		for (int c = Next[X]; c >= 21; c = Next[c]) {
			int k = KindOf(Pc(c));
			int ki = KindIndex(k);
			uint8_t v = PinClass(c, X);
			uint32_t bonus = 0;
			uint32_t wsum = (uint32_t)SqW(c) * (uint32_t)PRM(EV_ACT_SELF_WEIGHT[ki]);
			if (k != K_K) {
				const MoveOrder &mo = kMoveOrder[k];
				for (int i = 0; i < mo.n; i++) {
					int j = mo.s[i].j;
					if (!OnLine(j, v))
						continue;
					int d = Delta(X, j);
					uint32_t Bv = (uint32_t)PRM(EV_ACT_BONUS[ki][j]);
					uint32_t W = (uint32_t)PRM(EV_ACT_WEIGHT[ki][j]);
					int t = c + d;
					if (!mo.s[i].slide) {
						if (Pc(t) & WALL)
							continue;
						if (!(Pc(t) & sideBit))
							bonus += Bv;
						wsum += W * SqW(t);
						continue;
					}
					uint32_t sum = 0;
					while (Pc(t) == EMPTY) {
						sum += SqW(t);
						bonus += Bv;
						t += d;
					}
					if (!(Pc(t) & WALL)) {
						sum += SqW(t);
						if (!(Pc(t) & sideBit))
							bonus += Bv;
					}
					wsum += W * sum;
				}
			}
			uint32_t m = (bonus + (wsum >> 1)) >> 3;
			int r = X == BOTTOM ? Row(c) : 8 - Row(c);
			int f = X == BOTTOM ? c % 10 - 1 : 8 - (c % 10 - 1);
			uint32_t val = MinU(m + (uint32_t)PRM(EV_PST[ki][r][f]), (uint32_t)PRM(EV_ACT_CAP[ki]));
			SetKey(c, (uint8_t)((uint32_t)PRM(EV_ACT_KEY_BASE[ki]) + (val >> 5)));
		}
	}
}

// ---------------------------------------------------------------------------
// 7. Sorted piece lists (descending key; ties: later insert first)
// ---------------------------------------------------------------------------
void Engine::SortPieces()
{
	SortedNext[0] = 0;
	SortedNext[1] = 0;
	for (int X = BOTTOM; X <= TOP; X++)
		for (int c = Next[X]; c >= 21; c = Next[c]) {
			uint8_t key = Key(c);
			uint32_t prev = X, cur = SortedNext[X];
			while (key < Key(cur)) {
				prev = cur;
				cur = SortedNext[cur];
			}
			SortedNext[prev] = c;
			SortedNext[c] = cur;
		}
}

// ---------------------------------------------------------------------------
// 8. Records, pushes, record rays
// ---------------------------------------------------------------------------
void Engine::Push(int X, int t, uint32_t rec)
{
	uint32_t w = AtkRec[X][t];
	if ((w & 0xFF) == 0)
		AtkRec[X][t] = (w & 0xFFFF0000u) | rec;
	else
		AtkRec[X][t] = (w & 0xFFFFu) << 16 | rec;
}

void Engine::SetHi(int X, int t, uint32_t rec)
{
	AtkRec[X][t] = (AtkRec[X][t] & 0xFFFFu) | rec << 16;
}

void Engine::RecordRay(int X, int c, int d, bool counting)
{
	uint32_t rec = (uint32_t)Key(c) << 8 | (uint32_t)c;
	bool direct = true;
	int t = c;
	for (;;) {
		t += d;
		if (direct)
			Push(X, t, rec);
		else
			SetHi(X, t, rec);
		if (counting)
			AddCnt(t, X, PRM(EV_CTRL_ATTACK));
		uint8_t p = Pc(t);
		if (p == EMPTY)
			continue;
		if (p & WALL)
			return;
		bool own = X == BOTTOM ? !(p & SIDE_TOP) : (p & SIDE_TOP) != 0;
		int v = ContinueCode(p, d);
		if (v == 0)
			return;
		if (v == 1) {
			t += d;
			SetHi(X, t, rec);
			if (counting)
				AddCnt(t, X, PRM(EV_CTRL_ATTACK));
			if (!own)
				AtkRec[X][t] = (AtkRec[X][t] & 0xFFFFu) << 16 | rec;
			return;
		}
		direct = !own;
	}
}

// ---------------------------------------------------------------------------
// 9. Control map (first record build)
// ---------------------------------------------------------------------------
void Engine::ControlMap()
{
	uint32_t empty = (uint32_t)PRM(EV_REC_EMPTY_KEY) << 8;
	for (int c = 0; c < NSQ; c++) {
		AtkRec[BOTTOM][c] = AtkRec[TOP][c] = empty | empty << 16;
		Control[c] = 0;
	}
	for (int X = BOTTOM; X <= TOP; X++) {
		int markLane = X == BOTTOM ? 0 : 2;
		for (int c = SortedNext[X]; c != 0; c = SortedNext[c]) {
			int k = KindOf(Pc(c));
			uint8_t v = PinClass(c, X);
			uint8_t pd = Lane(PinRay[c], X == BOTTOM ? 1 : 3);
			uint32_t rec = (uint32_t)Key(c) << 8 | (uint32_t)c;
			if (k == K_K) {
				if (v == 0)
					for (int j = 0; j < 8; j++)
						AddCnt(c + Delta(X, j), X, PRM(EV_CTRL_ATTACK));
			} else {
				const MoveOrder &mo = kMoveOrder[k];
				for (int i = 0; i < mo.n; i++) {
					int j = mo.s[i].j;
					int d = Delta(X, j);
					bool on = OnLine(j, v);
					if (!mo.s[i].slide) {
						int t = c + d;
						if (on) {
							AddCnt(t, X, PRM(EV_CTRL_ATTACK));
							Push(X, t, rec);
						} else if (Lane(PinRay[t], markLane) & pd) {
							AddCnt(t, X, PRM(EV_CTRL_ATTACK));
						}
					} else if (on) {
						RecordRay(X, c, d, true);
					} else {
						int t = c;
						do {
							t += d;
							if (Lane(PinRay[t], markLane) & pd)
								AddCnt(t, X, PRM(EV_CTRL_ATTACK));
						} while (Pc(t) == EMPTY);
					}
				}
			}
			AddCnt(c, X, PRM(EV_CTRL_SELF));
		}
	}
}

// ---------------------------------------------------------------------------
// 10. HandComponent: slot 0, piece values, new keys
// ---------------------------------------------------------------------------
void Engine::HandComponent()
{
	for (int c = 0; c < NSQ; c++)
		PinRay[c] = 0;
	static const int kLen[7] = {19, 5, 5, 5, 5, 3, 3};
	auto hc = [&](int t, uint8_t n) -> uint32_t {
		// Counts beyond a curve do not occur in legal play; clamp to stay in bounds.
		int i = n < kLen[t] ? n : kLen[t] - 1;
		switch (t) {
		case 0: return (uint32_t)PRM(EV_HAND_P[i]);
		case 1: return (uint32_t)PRM(EV_HAND_L[i]);
		case 2: return (uint32_t)PRM(EV_HAND_N[i]);
		case 3: return (uint32_t)PRM(EV_HAND_S[i]);
		case 4: return (uint32_t)PRM(EV_HAND_G[i]);
		case 5: return (uint32_t)PRM(EV_HAND_B[i]);
		default: return (uint32_t)PRM(EV_HAND_R[i]);
		}
	};
	uint32_t h = 0;
	for (int t = 0; t < 7; t++)
		h = h + hc(t, Hand[BOTTOM][t]) - hc(t, Hand[TOP][t]);
	EvalSlot[0] = (int32_t)(h << 5);
	for (int X = BOTTOM; X <= TOP; X++)
		for (int c = Next[X]; c >= 21; c = Next[c]) {
			int ki = KindIndex(KindOf(Pc(c)));
			int32_t v = Value(X, c);
			int32_t v2 = (int32_t)((uint32_t)v + ((uint32_t)PV.adjust << 2));
			if (PV.count == 0)
				SetLane(SquareScratch[c], 3, 1);
			if (X == BOTTOM)
				EvalSlot[0] = (int32_t)((uint32_t)EvalSlot[0] + (uint32_t)v2);
			else
				EvalSlot[0] = (int32_t)((uint32_t)EvalSlot[0] - (uint32_t)v2);
			PinRay[c] = (uint32_t)v2;
			SetKey(c, (uint8_t)((uint32_t)PRM(EV_KEY_BASE[ki]) + ((uint32_t)v2 >> 5)));
		}
}

// ---------------------------------------------------------------------------
// 11. Attack records, rebuilt on the new keys
// ---------------------------------------------------------------------------
void Engine::AttackRecords()
{
	uint32_t empty = (uint32_t)PRM(EV_REC_EMPTY_KEY) << 8;
	for (int c = 0; c < NSQ; c++)
		AtkRec[BOTTOM][c] = AtkRec[TOP][c] = empty | empty << 16;
	for (int X = BOTTOM; X <= TOP; X++)
		for (int c = SortedNext[X]; c != 0; c = SortedNext[c]) {
			int k = KindOf(Pc(c));
			if (k == K_K)
				continue;
			uint8_t v = PinClass(c, X);
			uint32_t rec = (uint32_t)Key(c) << 8 | (uint32_t)c;
			const MoveOrder &mo = kMoveOrder[k];
			for (int i = 0; i < mo.n; i++) {
				int j = mo.s[i].j;
				if (!OnLine(j, v))
					continue;
				int d = Delta(X, j);
				if (!mo.s[i].slide)
					Push(X, c + d, rec);
				else
					RecordRay(X, c, d, false);
			}
		}
}

// ---------------------------------------------------------------------------
// 12. Exchange values
// ---------------------------------------------------------------------------
void Engine::ExchangeMap()
{
	for (int row = 0; row < 9; row++)
		for (int col = 0; col < 9; col++) {
			int c = SqCode(row, col);
			SetLane(Control[c], 2, (uint8_t)ExchangeBottom(c));
			SetLane(Control[c], 3, (uint8_t)ExchangeTop(c));
		}
}

// ---------------------------------------------------------------------------
// 13. Exposure: slot 1
// ---------------------------------------------------------------------------
void Engine::ExposureComponent()
{
	uint32_t acc = (uint32_t)EvalSlot[1];
	for (int row = 0; row < 9; row++)
		for (int col = 0; col < 9; col++) {
			int c = SqCode(row, col);
			uint32_t w = SqW(c);
			uint32_t nB = Cnt(c, BOTTOM), nT = Cnt(c, TOP);
			uint32_t x = MinU(Xc(c, BOTTOM), (uint32_t)PRM(EV_EXPO_CAP_HELD));
			uint32_t y = MinU(Xc(c, TOP), (uint32_t)PRM(EV_EXPO_CAP_HELD));
			if (nB != nT) {
				if (nB > nT)
					y += (uint32_t)PRM(EV_EXPO_MAJORITY);
				else
					x += (uint32_t)PRM(EV_EXPO_MAJORITY);
			}
			acc = acc + ((w * y) >> 4);
			acc = acc - ((w * x) >> 4);
			uint32_t e = MinU(Xchg(TOP, c, nT + TwinCount(TOP, c), nB), (uint32_t)PRM(EV_EXPO_CAP_THREAT));
			acc = acc + ((e * w) >> 5);
			uint32_t f = MinU(Xchg(BOTTOM, c, nB + TwinCount(BOTTOM, c), nT), (uint32_t)PRM(EV_EXPO_CAP_THREAT));
			acc = acc - ((f * w) >> 5);
		}
	EvalSlot[1] = (int32_t)acc >> 4;
}

// ---------------------------------------------------------------------------
// 14. Focus-square summary
// ---------------------------------------------------------------------------
void Engine::FocusSummary()
{
	FocusCtl = 0;
	FocusAtk = 0;
	if (FocusSq == 0)
		return;
	int f = (int)FocusSq;
	FocusCtl = (int32_t)Cnt(f, BOTTOM) - (int32_t)Cnt(f, TOP);
	FocusAtk = Popcount32(BottomMask(f)) - Popcount32(TopMask(f));
}

// ---------------------------------------------------------------------------
// 15. Mixing
// ---------------------------------------------------------------------------
void Engine::MixComponents()
{
	uint32_t s = 0;
	for (int i = 0; i < 10; i++)
		s += (uint32_t)EvalSlot[i] * (uint32_t)PRM(EV_MIX_WEIGHT[i]);
	Total1 = (int32_t)((uint32_t)((int32_t)s >> 4) + (uint32_t)PRM(EV_MIX_BIAS));
	uint32_t s2 = s + (uint32_t)EvalSlot[10] * (uint32_t)PRM(EV_MIX_WEIGHT[10]);
	Total2 = (int32_t)((uint32_t)((int32_t)s2 >> 4) + (uint32_t)PRM(EV_MIX_BIAS));
}

} // namespace st018
