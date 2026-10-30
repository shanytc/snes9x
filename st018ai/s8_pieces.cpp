// S8: control updaters, piece valuers, and the five evaluation components.
#include "st018ai.h"

#include <cstring>

namespace st018 {

namespace {

inline uint32_t MaxU(uint32_t a, uint32_t b) { return a > b ? a : b; }
inline int32_t MaxS(int32_t a, int32_t b) { return a > b ? a : b; }
// Unsigned division; the chip never divides by 0 with real parameters (0 keeps placeholder runs alive).
inline uint32_t UDiv(uint32_t x, uint32_t y) { return y ? x / y : 0; }
inline uint32_t Ror1(uint32_t x) { return (x >> 1) | (x << 31); }

// Reversible move (S8 1.1): the kind also moves in the opposite direction.
bool Reversible(int k, int j)
{
	if (j >= 8)
		return false;
	return (((kStepSet[k] | kSlideSet[k]) >> (7 - j)) & 1) != 0;
}

enum MoveKind { ZSTEP, XSTEP, ZSLIDE, XSLIDE };
struct ZMove {
	int8_t j;
	uint8_t kind;
	bool zoneFrom;  // the promotion zone test uses the from square (else the to square)
};
struct ZList {
	int n;
	ZMove s[8];
};

#define XGOLD(a, b, c, d, e, f) {6, {{a, XSTEP, false}, {b, XSTEP, false}, {c, XSTEP, false}, \
	{d, XSTEP, false}, {e, XSTEP, false}, {f, XSTEP, false}}}
// S8 5.2: TOP's move lists by kind (TOP's frame)
const ZList kTopMoves[16] = {
	{1, {{J_F, ZSTEP, false}}},                                                                 // P
	XGOLD(J_FL, J_F, J_B, J_FR, J_L, J_R),                                                      // +P
	{1, {{J_F, ZSLIDE, false}}},                                                                // L
	XGOLD(J_FL, J_F, J_B, J_FR, J_L, J_R),                                                      // +L
	{2, {{J_N1, ZSTEP, false}, {J_N2, ZSTEP, false}}},                                          // N
	XGOLD(J_FL, J_F, J_B, J_FR, J_L, J_R),                                                      // +N
	{5, {{J_FL, ZSTEP, false}, {J_BR, ZSTEP, true}, {J_F, ZSTEP, false}, {J_FR, ZSTEP, false},
		{J_BL, ZSTEP, true}}},                                                                  // S
	XGOLD(J_FL, J_F, J_B, J_FR, J_L, J_R),                                                      // +S
	XGOLD(J_FL, J_F, J_B, J_FR, J_L, J_R),                                                      // G
	{0, {}},                                                                                    // 9
	{4, {{J_FL, ZSLIDE, false}, {J_BR, ZSLIDE, true}, {J_FR, ZSLIDE, false}, {J_BL, ZSLIDE, true}}}, // B
	{8, {{J_F, XSTEP, false}, {J_L, XSTEP, false}, {J_R, XSTEP, false}, {J_B, XSTEP, false},
		{J_FL, XSLIDE, false}, {J_BR, XSLIDE, false}, {J_FR, XSLIDE, false}, {J_BL, XSLIDE, false}}}, // +B
	{4, {{J_F, ZSLIDE, false}, {J_B, ZSLIDE, true}, {J_L, ZSLIDE, false}, {J_R, ZSLIDE, true}}},     // R
	{8, {{J_FL, XSTEP, false}, {J_FR, XSTEP, false}, {J_BL, XSTEP, false}, {J_BR, XSTEP, false},
		{J_F, XSLIDE, false}, {J_B, XSLIDE, false}, {J_L, XSLIDE, false}, {J_R, XSLIDE, false}}},    // +R
	{0, {}},                                                                                    // K (special)
	{0, {}},                                                                                    // 15
};
// S8 6.3: BOTTOM's move lists (gold-like: B before F)
const ZList kBottomMoves[16] = {
	{1, {{J_F, ZSTEP, false}}},                                                                 // P
	XGOLD(J_FL, J_B, J_F, J_FR, J_L, J_R),                                                      // +P
	{1, {{J_F, ZSLIDE, false}}},                                                                // L
	XGOLD(J_FL, J_B, J_F, J_FR, J_L, J_R),                                                      // +L
	{2, {{J_N1, ZSTEP, false}, {J_N2, ZSTEP, false}}},                                          // N
	XGOLD(J_FL, J_B, J_F, J_FR, J_L, J_R),                                                      // +N
	{5, {{J_FL, ZSTEP, false}, {J_BR, ZSTEP, true}, {J_F, ZSTEP, false}, {J_FR, ZSTEP, false},
		{J_BL, ZSTEP, true}}},                                                                  // S
	XGOLD(J_FL, J_B, J_F, J_FR, J_L, J_R),                                                      // +S
	XGOLD(J_FL, J_B, J_F, J_FR, J_L, J_R),                                                      // G
	{0, {}},                                                                                    // 9
	{4, {{J_FL, ZSLIDE, false}, {J_BR, ZSLIDE, true}, {J_FR, ZSLIDE, false}, {J_BL, ZSLIDE, true}}}, // B
	{8, {{J_F, XSTEP, false}, {J_L, XSTEP, false}, {J_R, XSTEP, false}, {J_B, XSTEP, false},
		{J_FL, XSLIDE, false}, {J_BR, XSLIDE, false}, {J_FR, XSLIDE, false}, {J_BL, XSLIDE, false}}}, // +B
	{4, {{J_F, ZSLIDE, false}, {J_B, ZSLIDE, true}, {J_L, ZSLIDE, false}, {J_R, ZSLIDE, true}}},     // R
	{8, {{J_FL, XSTEP, false}, {J_FR, XSTEP, false}, {J_BL, XSTEP, false}, {J_BR, XSTEP, false},
		{J_F, XSLIDE, false}, {J_B, XSLIDE, false}, {J_L, XSLIDE, false}, {J_R, XSLIDE, false}}},    // +R
	{0, {}},                                                                                    // K (special)
	{0, {}},                                                                                    // 15
};
#undef XGOLD

} // namespace

// ---------------------------------------------------------------------------
// 2. Control updaters (moves on the line only)
// ---------------------------------------------------------------------------
void Engine::ChangeControl(int c, int sign)
{
	uint8_t p = Pc(c);
	if (p == EMPTY)
		return;
	int X = (p & SIDE_TOP) ? TOP : BOTTOM;
	uint8_t v = PinClass(c, X);
	int a = sign * (int)PRM(EV_CTRL_ATTACK);
	int s = sign * (int)PRM(EV_CTRL_SELF);
	int k = KindOf(p);
	if (!(k == K_K && v != 0)) {
		for (int j = 0; j < 10; j++)
			if ((kStepSet[k] >> j) & 1)
				if (OnLine(j, v))
					AddCnt(c + Delta(X, j), X, a);
		for (int j = 0; j < 8; j++) {
			if (!((kSlideSet[k] >> j) & 1) || !OnLine(j, v))
				continue;
			int d = Delta(X, j);
			int t = c;
			for (;;) {
				t += d;
				AddCnt(t, X, a);
				uint8_t q = Pc(t);
				if (q == EMPTY)
					continue;
				if (q & WALL)
					break;
				int w = ContinueCode(q, d);
				if (w == 1)
					AddCnt(t + d, X, a);
				if (w != 2)
					break;
			}
		}
	}
	AddCnt(c, X, s);
}

// ---------------------------------------------------------------------------
// 3. Limit variants
// ---------------------------------------------------------------------------
uint32_t Engine::MoverLimitTopTwin(int T, int s)
{
	uint32_t o1 = RecKey(AtkRec[BOTTOM][T]), o2 = RecKey(AtkRec[BOTTOM][T] >> 16);
	uint32_t k = Lane(TwinMap[BOTTOM][T], 1);
	if (o1 >= k) {
		o2 = o1;
		o1 = k;
	} else if (o2 >= k) {
		o2 = k;
	}
	uint32_t r = LimitCore(TOP, T, s, Cnt(T, TOP), (uint32_t)Cnt(T, BOTTOM) + TwinCount(BOTTOM, T),
		RecKey(AtkRec[TOP][T]), RecKey(AtkRec[TOP][T] >> 16), o1, o2);
	MoverLimitLast[TOP] = (uint8_t)r;
	return r;
}

uint32_t Engine::MoverLimitBottomPromo(int T, int s, uint32_t &bonus)
{
	int a = AtkRec[TOP][T] & 0xFF;
	if (a >= 81 || T >= 81) {
		bonus = (uint32_t)PRM(EVP_PROMO_KEY[KindIndex(KindOf(Pc(a)))]);
		if (bonus != 0) {
			uint32_t r = LimitCore(BOTTOM, T, s, Cnt(T, BOTTOM), Cnt(T, TOP), RecKey(AtkRec[BOTTOM][T]),
				RecKey(AtkRec[BOTTOM][T] >> 16), RecKey(AtkRec[TOP][T]) + bonus, RecKey(AtkRec[TOP][T] >> 16));
			MoverLimitLast[BOTTOM] = (uint8_t)r;
			return r;
		}
	}
	bonus = 0;
	return MoverLimit(BOTTOM, T, s);
}

// ---------------------------------------------------------------------------
// 4. Piece valuers
// ---------------------------------------------------------------------------
int32_t Engine::Value(int X, int c)
{
	PV.bonus = PV.best = PV.adjust = 0;
	PV.count = 0;
	uint8_t p = Pc(c);
	int k = KindOf(p);
	int ki = KindIndex(k);
	uint8_t v0 = PinClass(c, X);
	uint32_t val = (uint32_t)SqW(c) * (uint32_t)PRM(EVP_VAL_SELF_WEIGHT[ki]);
	if (k == K_K) {
		if (v0 == 0)
			PV.count += 1;
	} else {
		const MoveOrder &mo = kMoveOrder[k];
		for (int i = 0; i < mo.n; i++) {
			int j = mo.s[i].j;
			if (!OnLine(j, v0))
				continue;
			int d = Delta(X, j);
			uint32_t W = (uint32_t)PRM(EVP_VAL_DIR_WEIGHT[ki][j]);
			uint32_t acc = 0;
			int t = c + d;
			if (!mo.s[i].slide) {
				if (Pc(t) & WALL)
					continue;
				Reach(X, c, t, acc);
				Prey(X, c, t);
				val += acc * W;
				continue;
			}
			while (Pc(t) == EMPTY) {
				Reach(X, c, t, acc);
				t += d;
			}
			if (!(Pc(t) & WALL)) {
				Reach(X, c, t, acc);
				Prey(X, c, t);
			}
			val += acc * W;
		}
	}
	int r = X == BOTTOM ? Row(c) : 8 - Row(c);
	int f = X == BOTTOM ? c % 10 - 1 : 8 - (c % 10 - 1);
	val = (uint32_t)PRM(EV_PST[ki][r][f]) + (val >> 4);
	if (p == (X == BOTTOM ? KING_BOTTOM : KING_TOP))
		return (int32_t)val;
	uint32_t n = (uint32_t)PRM(EVP_VAL_STUCK_SHIFT[ki]) & 0xFF;
	if (PV.count == 0 && n != 0)
		val = val - (n >= 32 ? 0 : val >> n);
	val = val + (uint32_t)PV.bonus;
	int32_t sv = (int32_t)val;
	if (sv > PRM(EV_ACT_CAP[ki]))
		sv = PRM(EV_ACT_CAP[ki]);
	if (sv < 0)
		sv = 0;
	return sv;
}

// 4.2
void Engine::Reach(int X, int c, int t, uint32_t &acc)
{
	uint32_t L = MoverLimit(X, t, c);
	uint32_t E = X == BOTTOM ? ExchangeTop(t) : ExchangeBottom(t);
	uint8_t sideBit = X == BOTTOM ? SIDE_BOTTOM : SIDE_TOP;
	int32_t w = 0;
	if (L >= (uint32_t)((int32_t)Key(c) - PRM(EVP_REACH_KEY_SLACK)) && !(Pc(t) & sideBit)) {
		w += PRM(EVP_REACH_SAFE);
		PV.count += 1;
		if ((int32_t)(E - L) >= PRM(EVP_REACH_GAP))
			w += PRM(EVP_REACH_SAFE_MARGIN);
	} else if ((int32_t)(E - L) >= PRM(EVP_REACH_GAP)) {
		w += PRM(EVP_REACH_OPEN_MARGIN);
	}
	if (E != 0)
		w += PRM(EVP_REACH_CONTESTED);
	else if ((int)(AtkRec[X][t] & 0xFF) == c)
		w += PRM(EVP_REACH_SOLE_BASE) - (int32_t)Key(c);
	acc += ((uint32_t)SqW(t) * (uint32_t)w) >> 7;
}

// 4.3
void Engine::Prey(int X, int c, int t)
{
	static const int kUnpromotedKi[8] = {0, 2, 4, 6, 8, 9, 11, 13};
	uint8_t q = Pc(t);
	if (!(q & (X == BOTTOM ? SIDE_TOP : SIDE_BOTTOM)))
		return;
	int32_t a = PRM(EV_KEY_BASE[kUnpromotedKi[(q >> 2) & 7]]);
	int32_t b = PRM(EV_KEY_BASE[KindIndex(KindOf(Pc(c)))]);
	if (b < a)
		b = a;
	if (2 * a - b >= 0)
		PV.bonus += 2 * a - b;
	uint32_t e = X == BOTTOM ? ExchLast[TOP] : ExchLast[BOTTOM];
	int32_t g = (int32_t)Key(t) - (int32_t)Sub0(Key(c), e);
	if (g <= 0)
		return;
	if (PV.best < g) {
		PV.adjust = PV.best;
		PV.best = g;
	} else if (PV.adjust < g) {
		PV.adjust = g;
	}
}

// ---------------------------------------------------------------------------
// 5. TopThreats
// ---------------------------------------------------------------------------
void Engine::TopThreats()
{
	std::memset(T, 0, sizeof(T));
	TSecond = 0;
	std::memset(Q, 0, sizeof(Q));
	std::memset(G, 0, sizeof(G));
	topMode = 0;
	for (int c = Next[TOP]; c >= 21; c = Next[c])
		TopPiece(c, KindOf(Pc(c)), PinClass(c, TOP));
	TopForks();

	// 5.7 conflict repair of T[2]
	auto meets = [&](const ThreatRec &r, int i) { return r.from == T[i].from || r.to == T[i].to; };
	auto meetsBoth = [&](const ThreatRec &r) { return meets(r, 0) && meets(r, 1); };
	if (meetsBoth(T[2])) {
		if (!meetsBoth(T[3]))
			T[2] = T[3];
		else if (!meetsBoth(T[4]))
			T[2] = T[4];
	}

	// 5.8 line marks in SquareScratch.b0
	for (int i = 0; i < 3; i++) {
		uint8_t bit = (uint8_t)(1 << i);
		int from = T[i].from;
		if (from == 0)
			break;
		if (from < 8)
			continue;
		auto mark = [&](int s) {
			if (i == 0)
				SetLane(SquareScratch[s], 0, 1);
			else
				OrLane(SquareScratch[s], 0, bit);
		};
		mark(from);
		int line = T[i].line;
		if (line != 0)
			for (int s = from + line; Pc(s) == EMPTY; s += line)
				mark(s);
	}
}

// 5.2
void Engine::TopPiece(int c, int k, uint8_t v)
{
	if (k == K_K) {
		if (v != 0)
			return;
		for (int j = 0; j < 8; j++) {
			int t = c + Delta(TOP, j);
			if (SlideAtk[c] & (1u << (7 - j)))
				continue;
			if (!(Pc(t) & SIDE_BOTTOM))
				continue;
			if (BottomMask(t) != 0)
				continue;
			threatLine = 0;
			TopCapture(c, t, false);
		}
		return;
	}
	const ZList &zl = kTopMoves[k];
	for (int i = 0; i < zl.n; i++) {
		const ZMove &zm = zl.s[i];
		if (!OnLine(zm.j, v))
			continue;
		int d = Delta(TOP, zm.j);
		int t = c + d;
		switch (zm.kind) {
		case ZSTEP:
			if ((Pc(t) & 0xA0) == 0) {
				threatLine = 0;
				TopCapture(c, t, (zm.zoneFrom ? c : t) >= 81);
			}
			break;
		case XSTEP:
			if (Pc(t) & SIDE_BOTTOM) {
				threatLine = 0;
				TopCapture(c, t, false);
			}
			break;
		case ZSLIDE:
			threatLine = 0;
			while (Pc(t) == EMPTY) {
				TopCapture(c, t, (zm.zoneFrom ? c : t) >= 81);
				LineGuard(t, d);
				t += d;
			}
			if (Pc(t) & SIDE_BOTTOM)
				TopCapture(c, t, (zm.zoneFrom ? c : t) >= 81);
			break;
		case XSLIDE:
			threatLine = 0;
			while (Pc(t) == EMPTY) {
				LineGuard(t, d);
				t += d;
			}
			if (Pc(t) & SIDE_BOTTOM)
				TopCapture(c, t, false);
			break;
		}
	}
}

// 5.3
void Engine::TopCapture(int c, int t, bool promote)
{
	if (!promote && Pc(t) == EMPTY)
		return;
	RemoveControl(t);
	uint8_t orig = Pc(c), cap = Pc(t), k0 = Key(t);
	SetPc(t, (uint8_t)(orig | (promote ? 2 : 0)));
	SetPc(c, EMPTY);
	SetKey(t, Key(c));
	int32_t val = Value(TOP, t);
	val = (int32_t)((uint32_t)val + ((uint32_t)PV.adjust << 3));
	SetKey(t, k0);
	SetPc(c, orig);
	SetPc(t, cap);
	int32_t delta = (int32_t)((uint32_t)val - (uint32_t)PieceVal(c)) >> 5;
	AddControl(t);
	int32_t a = Key(c), b = Key(t);
	threatExtra = 0;
	uint32_t gain;
	int32_t second;
	if ((uint32_t)b >= PRM(EVP_KING_KEY)) {
		gain = (uint32_t)b;
		second = b;
	} else {
		int32_t a2 = a + delta, b2 = b + delta;
		if (b2 <= 0)
			return;
		threatExtra = MaxS(delta, 0);
		uint32_t L = MoverLimit(TOP, t, c);
		uint32_t r1 = Sub0((uint32_t)a2, L);
		uint32_t r3 = TwinCount(BOTTOM, t) != 0 ? Sub0((uint32_t)a2, MoverLimitTopTwin(t, c)) : r1;
		int32_t g = (int32_t)((uint32_t)b2 - r1);
		if (g < 0)
			return;
		gain = (uint32_t)g;
		second = (int32_t)((uint32_t)b2 - r3);
	}
	RecordThreat(gain, second, c, t);
}

// 5.4
void Engine::LineGuard(int t, int d)
{
	if (threatLine != 0)
		return;
	uint32_t n = Cnt(t, BOTTOM);
	if (n < PRM(EVP_LINE_GUARD))
		return;
	if (n > PRM(EVP_LINE_GUARD)) {
		threatLine = d;
		return;
	}
	const uint8_t *h = Hand[BOTTOM];
	if (h[0] | h[1] | h[2] | h[3])
		threatLine = d;
}

// 5.5
void Engine::RecordThreat(uint32_t gain, int32_t second, int from, int to)
{
	if (topMode != 0) {
		if (forkBest < gain) {
			forkBest = gain;
			forkType = topMode;
			forkSq = (uint32_t)from;
		}
		return;
	}
	InsertThreat(gain, second, from, to);
}

void Engine::InsertThreat(uint32_t gain, int32_t second, int from, int to)
{
	if (T[4].gain >= gain)
		return;
	int i = T[3].gain >= gain ? 4 : T[2].gain >= gain ? 3 : T[1].gain >= gain ? 2 : T[0].gain >= gain ? 1 : 0;
	for (int k = 4; k > i; k--)
		T[k] = T[k - 1];
	T[i] = {gain, from, to, threatExtra, threatLine};
	if (i == 0)
		TSecond = (second < 0 || threatLine != 0) ? 0 : second;
}

// 5.6
void Engine::TopForks()
{
	forkBest = forkType = forkSq = 0;
	int K = KingSq[BOTTOM];
	if (IsPadding(K))
		return;  // both kings are assumed present (S8 10)
	uint8_t k0 = Key(K);
	uint32_t pv0 = PinRay[K];
	SetPc(K, EMPTY);
	SetKey(K, 0);
	PinRay[K] = 0;
	for (int t = 2; t <= 6; t++) {
		if (Hand[TOP][t] == 0)
			continue;
		topMode = (uint32_t)t;
		auto tryAt = [&](int s) {
			if (Pc(s) != EMPTY || Xc(s, BOTTOM) < PRM(EVP_FORK_SAFE))
				return;
			SetPc(s, (uint8_t)(SIDE_TOP | t << 2));
			SetKey(s, PRM(EVP_FORK_KEY[t]));
			PinRay[s] = (uint32_t)PRM(EVP_FORK_VAL[t]);
			TopPiece(s, 2 * t, 0);
			SetPc(s, EMPTY);
			SetKey(s, 0);
			PinRay[s] = 0;
		};
		auto rays = [&](std::initializer_list<int> es) {
			for (int e : es)
				for (int s = K + e; Pc(s) == EMPTY; s += e)
					tryAt(s);
		};
		switch (t) {
		case 2: for (int e : {-21, -19}) tryAt(K + e); break;
		case 3: for (int e : {-10, -11, -9, 9, 11}) tryAt(K + e); break;
		case 4: for (int e : {-10, -11, -9, -1, 1, 10}) tryAt(K + e); break;
		case 5: rays({-11, -9, 9, 11}); break;
		case 6: rays({-10, -1, 1, 10}); break;
		}
	}
	SetPc(K, KING_BOTTOM);
	SetKey(K, k0);
	PinRay[K] = pv0;
	if (forkBest != 0) {
		threatLine = 0;
		threatExtra = 0;
		InsertThreat(forkBest, 0, (int)forkType, (int)forkSq);
	}
}

// ---------------------------------------------------------------------------
// 6. BottomCandidates
// ---------------------------------------------------------------------------
void Engine::BottomCandidates()
{
	// 6.1 focus and the baseline record
	if (EvalMode != 0) {
		TSecond = (int32_t)T[0].gain;
		FocusSq = (uint32_t)T[0].to;
	} else if (FocusSq != (uint32_t)T[0].to) {
		FocusSq = (uint32_t)T[0].to;
		uint32_t r;
		if (T[0].line != 0) {
			int f0 = T[0].from, d = T[0].line;
			if (T[1].from == f0 && T[1].line == d) {
				if (T[2].from == f0 && T[2].line == d)
					r = 0;
				else
					r = T[2].to != T[0].to ? T[2].gain : 0;
			} else {
				r = T[1].to != T[0].to ? T[1].gain : T[2].to != T[0].to ? T[2].gain : 0;
			}
		} else if (T[0].from < 8) {
			r = T[1].from >= 8 ? T[1].gain : T[2].from >= 8 ? T[2].gain : 0;
		} else {
			r = (uint32_t)TSecond;
			if (T[1].to != T[0].to) {
				if (r < T[1].gain)
					r = T[1].gain;
			} else if (T[2].to != T[0].to) {
				if (r < T[2].gain)
					r = T[2].gain;
			}
		}
		int32_t q = (int32_t)(T[0].gain - r - (uint32_t)PRM(EVP_FOCUS_MARGIN));
		if (q >= 0)
			Q[0].v = (uint32_t)q;
	}

	// 6.2
	botMode = 0;
	rot = 0x01010101u;
	for (int c = Next[BOTTOM]; c >= 21; c = Next[c]) {
		rot = Ror1(rot);
		BottomPiece(c, KindOf(Pc(c)), PinClass(c, BOTTOM));
	}
	if (BottomForks())
		return;  // the "lost" return: no null bump
	for (int i = 0; i < 3; i++)
		if (Q[i].v != 0 && Q[i].from == 0 && Q[i].to == 0)
			Q[i].v += (uint32_t)PRM(EVP_NULL_BUMP);
}

// 6.3
void Engine::BottomPiece(int c, int k, uint8_t v)
{
	if (k == K_K) {
		if (v != 0)
			return;
		for (int j = 0; j < 8; j++) {
			int t = c + D[j];
			lastFlag = 1;
			if (SlideAtk[c] & (1u << (16 + 7 - j)))
				continue;
			if (Pc(t) & 0xC0)
				continue;
			if (TopMask(t) != 0)
				continue;
			BottomMove(c, t, false, 1);
		}
		return;
	}
	ZList zl = kBottomMoves[k];
	if (v == LINE_FILE && IsGoldLike(k)) {
		// pinned on the file: F before B
		zl.n = 2;
		zl.s[0] = {J_F, XSTEP, false};
		zl.s[1] = {J_B, XSTEP, false};
	}
	for (int i = 0; i < zl.n; i++) {
		const ZMove &zm = zl.s[i];
		if (!OnLine(zm.j, v))
			continue;
		uint32_t flag = Reversible(k, zm.j) ? 1 : 0;
		lastFlag = flag;
		int d = D[zm.j];
		int t = c + d;
		bool z = zm.kind == ZSTEP || zm.kind == ZSLIDE;
		auto promo = [&](int to) { return z && (zm.zoneFrom ? c : to) < 51; };
		if (zm.kind == ZSTEP || zm.kind == XSTEP) {
			if ((Pc(t) & 0xC0) == 0)
				BottomMove(c, t, promo(t), flag);
			continue;
		}
		while (Pc(t) == EMPTY) {
			BottomMove(c, t, promo(t), flag);
			t += d;
		}
		if (Pc(t) & SIDE_TOP)
			BottomMove(c, t, promo(t), flag);
	}
}

// 6.4
void Engine::BottomMove(int c, int t, bool promote, uint32_t flag)
{
	int32_t r3 = 0, r4 = 0;
	bool hypo = true;
	if (!promote) {
		PV.best = 0;
		r3 = Key(c);
		r4 = Key(t);
		if (r4 == 0)
			hypo = false;
	}
	if (hypo) {
		RemoveControl(c);
		RemoveControl(t);
		uint8_t orig = Pc(c), cap = Pc(t), k0 = Key(t);
		SetPc(t, (uint8_t)(orig | (promote ? 2 : 0)));
		SetPc(c, EMPTY);
		SetKey(t, Key(c));
		AddControl(t);
		int32_t val = Value(BOTTOM, t);
		RemoveControl(t);
		val = (int32_t)((uint32_t)val + ((uint32_t)PV.adjust << 3));
		SetKey(t, k0);
		SetPc(c, orig);
		SetPc(t, cap);
		int32_t delta = (int32_t)((uint32_t)val - (uint32_t)PieceVal(c)) >> 5;
		AddControl(t);
		AddControl(c);
		r4 = (int32_t)Key(t) + delta;
		r3 = delta + (int32_t)Key(c);
	}
	if (r4 > 0 && EvalMode != 0)
		r4 = r4 + (r4 >> 2);
	uint32_t bonus = 0;
	MoverLimitBottomPromo(t, c, bonus);
	r3 = (int32_t)((uint32_t)r3 + bonus);

	// 5. tail
	uint32_t ur3 = Sub0((uint32_t)r3, MoverLimitLast[BOTTOM]);
	uint32_t cover = ur3 + (uint32_t)PV.best;
	int32_t gain = (int32_t)((uint32_t)r4 - ur3);
	uint32_t g0 = T[0].gain;
	uint32_t r;
	uint8_t b0 = Lane(SquareScratch[t], 0);
	lastT = t;
	lastGain = gain;
	if ((b0 & 1) || c == T[0].to) {
		r = T[1].gain;
		if ((b0 & 2) || c == T[1].to) {
			r = T[2].gain;
			if ((b0 & 4) || c == T[2].to)
				r = 0;
		}
		if (c == T[0].to && t != T[0].from)
			r = MaxU(r, (uint32_t)T[0].extra);
	} else {
		if (gain <= 0) {
			lastR = g0;
			return;
		}
		r = g0;
	}
	uint32_t relief = g0 - r;
	r = MinU(r, cover);
	lastR = r;
	int32_t sum = (int32_t)(relief + r + (uint32_t)gain);

	// 6
	if (EvalMode != 0) {
		if (botMode != 0)
			return;
		if (sum > PRM(EVP_PREP_MARK_MIN)) {
			SetLane(SquareScratch[c], 2, (uint8_t)rot);
			OrLane(SquareScratch[t], 2, (uint8_t)rot);
		}
		return;
	}
	// 7
	if (botMode != 0) {
		if (sum > 0 && sum > (int32_t)fbest.v)
			fbest = {(uint32_t)sum, flag, cover, gain, (int32_t)botMode, c};
		return;
	}
	// 8
	RecordCandidate(relief, cover, r, gain, flag, c, t, t);
}

// 6.5
void Engine::RecordCandidate(uint32_t relief, uint32_t cover, uint32_t r, int32_t gain, uint32_t flag, int from,
	int to, int msq)
{
	if (SearchMarkB == 0) {
		if ((uint32_t)from == SearchMarkA)
			return;
	} else if ((SearchMarkA >= 8 || (uint32_t)from == SearchMarkA) && (uint32_t)to == SearchMarkB) {
		return;
	}
	if ((uint32_t)to == SearchMarkC)
		return;

	bool doQ = true;
	if (CheckerSq != 0 && to != CheckerSq && from != KingSq[BOTTOM])
		if (CheckStep == 0 || !(Lane(SquareScratch[msq], 0) & 1))
			doQ = false;
	if (doQ) {
		uint32_t v = relief + r + (uint32_t)gain;
		if ((int32_t)v > 0) {
			auto beats = [&](int k) { return v > Q[k].v || (v == Q[k].v && gain > Q[k].gain); };
			if (beats(2)) {
				int i = !beats(1) ? 2 : !beats(0) ? 1 : 0;
				for (int k = 2; k > i; k--)
					Q[k] = Q[k - 1];
				Q[i] = {v, flag, cover, gain, from, to};
			}
		}
	}
	if (gain > G[4].gain) {
		int i = gain <= G[3].gain ? 4 : gain <= G[2].gain ? 3 : gain <= G[1].gain ? 2 : gain <= G[0].gain ? 1 : 0;
		for (int k = 4; k > i; k--)
			G[k] = G[k - 1];
		G[i] = {gain, from, to};
	}
}

// 6.6: returns true for the "lost" return
bool Engine::BottomForks()
{
	std::memset(&fbest, 0, sizeof(fbest));
	int KT = KingSq[TOP];
	if (IsPadding(KT))
		return false;  // both kings are assumed present (S8 10)
	uint8_t k0 = Key(KT);
	uint32_t pv0 = PinRay[KT];
	SetPc(KT, EMPTY);
	SetKey(KT, 0);
	PinRay[KT] = 0;
	bool tried = false;
	for (int t = 2; t <= 6; t++) {
		if (Hand[BOTTOM][t] == 0)
			continue;
		botMode = (uint32_t)t;
		auto tryAt = [&](int s) {
			if (Pc(s) != EMPTY || Xc(s, TOP) < PRM(EVP_FORK_SAFE))
				return;
			tried = true;
			SetPc(s, (uint8_t)(SIDE_BOTTOM | t << 2));
			SetKey(s, PRM(EVP_FORK_KEY[t]));
			PinRay[s] = (uint32_t)PRM(EVP_FORK_VAL[t]);
			BottomPiece(s, 2 * t, 0);
			SetPc(s, EMPTY);
			SetKey(s, 0);
			PinRay[s] = 0;
		};
		auto rays = [&](std::initializer_list<int> es) {
			for (int e : es)
				for (int s = KT + e; Pc(s) == EMPTY; s += e)
					tryAt(s);
		};
		switch (t) {
		case 2: for (int e : {21, 19}) tryAt(KT + e); break;
		case 3: for (int e : {10, 11, 9, -9, -11}) tryAt(KT + e); break;
		case 4: for (int e : {10, 11, 9, 1, -1, -10}) tryAt(KT + e); break;
		case 5: rays({11, 9, -9, -11}); break;
		case 6: rays({10, 1, -1, -10}); break;
		}
	}
	SetPc(KT, KING_TOP);
	SetKey(KT, k0);
	PinRay[KT] = pv0;
	if (!tried)
		return false;
	if (fbest.v != 0)
		RecordCandidate(fbest.v, fbest.cover, lastR, fbest.gain, fbest.flag, fbest.from, fbest.to, lastT);
	return true;
}

// ---------------------------------------------------------------------------
// 7. ExchangeForecast: slots 5, 6, 7, 8, 10
// ---------------------------------------------------------------------------
void Engine::ExchangeForecast()
{
	SearchMarkA = SearchMarkB = 0;
	ThreatRec wT[5];
	CandRec wQ[3];
	GainRec wG[5];
	std::memcpy(wT, T, sizeof(T));
	std::memcpy(wQ, Q, sizeof(Q));
	std::memcpy(wG, G, sizeof(G));
	int32_t wSecond = TSecond;
	auto restore = [&]() {
		std::memcpy(T, wT, sizeof(T));
		std::memcpy(Q, wQ, sizeof(Q));
		std::memcpy(G, wG, sizeof(G));
		TSecond = wSecond;
	};
	ForecastSlots F[3] = {};
	F[0] = Forecast();
	bool q1 = (int32_t)wQ[1].v > 0, q2 = (int32_t)wQ[2].v > 0;
	if (q1) {
		restore();
		Q[0] = Q[1];
		F[1] = Forecast();
		if (q2) {
			restore();
			Q[0] = Q[2];
			F[2] = Forecast();
		}
	}
	restore();
	int32_t s[3];
	for (int i = 0; i < 3; i++)
		s[i] = F[i].s5 - F[i].s6 + F[i].s7 - F[i].s8;
	int choice = 0;
	if (q1) {
		if (s[0] < s[1])
			choice = (q2 && s[1] < s[2]) ? 2 : 1;
		else
			choice = (q2 && s[0] < s[2]) ? 2 : 0;
	}
	EvalSlot[5] = F[choice].s5;
	EvalSlot[6] = F[choice].s6;
	EvalSlot[7] = F[choice].s7;
	EvalSlot[8] = F[choice].s8;
	EvalSlot[10] = F[choice].s10;
	if (!(choice == 0 && (int32_t)Q[0].v <= PRM(EVP_MARK_MIN))) {
		SearchMarkA = (uint32_t)Q[choice].from;
		SearchMarkB = (uint32_t)Q[choice].to;
	}
}

// 7.3
ForecastSlots Engine::Forecast()
{
	const int32_t MIN = PRM(EVP_FORECAST_MIN);
	ForecastSlots f = {0, 0, 0, 0, 0};
	CandRec Q0 = Q[0];
	auto clearT = [&](int i) { T[i].gain = 0; T[i].from = 0; T[i].to = 0; };
	auto copyT = [&](int dst, int src) { T[dst].gain = T[src].gain; T[dst].from = T[src].from; T[dst].to = T[src].to; };

	// 2. drop G entries tied to Q0, then compact (at most three copies)
	for (int i = 0; i < 5; i++)
		if (G[i].from == Q0.from || G[i].to == Q0.to)
			G[i] = {0, 0, 0};
	for (int i = 0, n = 0; i < 5 && n < 3; i++)
		if (G[i].gain != 0)
			G[n++] = G[i];

	// 3. adjust T to Q0
	if (Q0.from == 0 && Q0.to == 0 && Q0.v != 0) {
		if (T[0].line == 0) {
			T[0].gain = (uint32_t)TSecond;
			for (int i = 1; i <= 2; i++)
				if (T[i].to == T[0].to)
					clearT(i);
		} else {
			clearT(0);
			for (int i = 1; i <= 2; i++)
				if (T[i].from == 0 && T[i].line == T[0].line)
					clearT(i);
		}
	} else {
		uint32_t nB = (uint32_t)Cnt(Q0.from, BOTTOM) + (Q0.flag != 0 ? 1 : 0);
		uint32_t nT = Cnt(Q0.from, TOP);
		uint8_t m = Lane(SquareScratch[Q0.to], 0);
		for (int i = 0; i < 3; i++) {
			if (m & (1 << i)) {
				clearT(i);
			} else if (T[i].to == Q0.from) {
				T[i].gain = nB < nT ? (uint32_t)T[i].extra : 0;
				T[i].from = T[i].to = 0;
			}
		}
	}

	// 4. sort T[0..2] by gain, descending (signed)
	auto cx = [&](int a, int b) {
		if ((int32_t)T[a].gain < (int32_t)T[b].gain) {
			std::swap(T[a].gain, T[b].gain);
			std::swap(T[a].from, T[b].from);
			std::swap(T[a].to, T[b].to);
		}
	};
	cx(0, 1);
	cx(1, 2);
	cx(0, 1);

	// 5.
	f.s5 = Q0.gain + (int32_t)Q0.cover;
	if (f.s5 == 0 && Q0.v == 0)
		f.s5 = MIN;

	// 6.
	auto gMeetsT0 = [&](const GainRec &g) { return g.from == T[0].to || g.to == T[0].from; };
	int32_t r4 = !gMeetsT0(G[0]) ? G[0].gain : !gMeetsT0(G[1]) ? G[1].gain : !gMeetsT0(G[2]) ? G[2].gain : 0;

	bool toStep10 = false;
	if ((int32_t)((uint32_t)G[0].gain - (uint32_t)r4 + T[0].gain) < (int32_t)Q0.cover) {
		// 7.
		f.s10 = (int32_t)(Q0.v - T[0].gain);
		copyT(2, 1);
		copyT(1, 0);
		T[0].gain = Q0.cover;
		T[0].from = 0;
		T[0].to = 0;
	} else {
		// 8.
		f.s10 = (int32_t)(Q0.v - Q0.cover);
		int f0 = T[0].from, t0 = T[0].to;
		for (int i = 1; i <= 2; i++)
			if (T[i].from == f0 || T[i].to == t0)
				clearT(i);
		if (T[1].gain == 0) {
			copyT(1, 2);
			clearT(2);
		}
		if (T[1].gain < Q0.cover) {
			copyT(2, 1);
			T[1].gain = Q0.cover;
			T[1].from = 0;
			T[1].to = 0;
		}
		if (gMeetsT0(G[0])) {
			f.s6 = (int32_t)MaxU(T[0].gain, (uint32_t)MIN);
			if (!gMeetsT0(G[1]))
				G[0] = G[1];
			else if (!gMeetsT0(G[2]))
				G[0] = G[2];
			else
				G[0] = {0, 0, 0};
			toStep10 = true;
		}
	}

	// 9.
	if (!toStep10) {
		if ((int32_t)T[0].gain < MIN)
			T[0].gain = (uint32_t)MIN;
		int u = G[0].to;
		if (TwinCount(TOP, u) == 0 && Lane(SquareScratch[u], 3) != 0) {
			f.s6 = (int32_t)T[0].gain;
		} else {
			GainRec g = G[1].to != u ? G[1] : G[2].to != u ? G[2] : GainRec{0, 0, 0};
			if ((int32_t)((uint32_t)G[0].gain - (uint32_t)g.gain) <= (int32_t)T[0].gain) {
				f.s6 = (int32_t)T[0].gain;
			} else {
				f.s6 = 0;
				G[0] = g;
				copyT(2, 1);
				copyT(1, 0);
			}
		}
	}

	// 10.
	int32_t a = MaxS(G[0].gain, MIN), b = MaxS((int32_t)T[1].gain, MIN), c3 = MaxS((int32_t)T[2].gain, MIN);
	auto tMeetsG0 = [&](const ThreatRec &t) { return t.from == G[0].to || t.to == G[0].from; };
	if (tMeetsG0(T[1])) {
		f.s7 = a;
		f.s8 = MIN;
		if (!tMeetsG0(T[2]))
			f.s8 = c3;
	} else {
		int32_t e = tMeetsG0(T[2]) ? MIN : c3;
		if (b - e > a) {
			f.s7 = 0;
			f.s8 = c3;
		} else {
			f.s7 = a;
			f.s8 = b;
		}
	}
	return f;
}

// ---------------------------------------------------------------------------
// 8. KingShelter: slot 2
// ---------------------------------------------------------------------------
uint32_t Engine::ShelterSquare(int X, int s)
{
	int Y = 1 - X;
	uint8_t xbit = X == BOTTOM ? SIDE_BOTTOM : SIDE_TOP;
	uint8_t p = Pc(s);
	if ((p & xbit) || (p & WALL))
		return (uint32_t)PRM(EVP_KS_BLOCKED);
	if ((X == BOTTOM ? TopMask(s) : BottomMask(s)) != 0)
		return (uint32_t)PRM(EVP_KS_BLOCKED);
	uint32_t risk = 0;
	int32_t room = PRM(EVP_KS_ROOM_BASE);
	if (TwinCount(Y, s) == 0)
		room += PRM(EVP_KS_ROOM_QUIET);
	for (int j = 0; j < 8; j++) {
		int n = s + Delta(X, j);
		int g = j < 3 ? 0 : j < 5 ? 1 : 2;
		if (Pc(n) & WALL)
			continue;
		int32_t own = Cnt(n, X), en = Cnt(n, Y);
		uint32_t half = X == BOTTOM ? (SlideAtk[n] & 0xFF) : ((SlideAtk[n] >> 16) & 0xFF);
		if (half & ~2u)
			own -= PRM(EVP_KS_SLIDE_DISCOUNT);
		auto clampIdx = [](int32_t x) { return x < 0 ? 0 : x > 12 ? 12 : x; };
		risk += PRM(EVP_KS_RISK[g][clampIdx(en - own + PRM(EVP_KS_RISK_BIAS))]);
		risk += PRM(EVP_KS_RISK[g][clampIdx(en + (int32_t)TwinCount(Y, n) - own + PRM(EVP_KS_RISK_BIAS))]);
		if (!(Pc(n) & xbit) && (X == BOTTOM ? TopMask(n) : BottomMask(n)) == 0)
			room += PRM(EVP_KS_ROOM_FREE[g]);
	}
	risk >>= 1;
	uint32_t uroom = MinU((uint32_t)room, PRM(EVP_KS_ROOM_CAP));
	uint32_t v = UDiv(PRM(EVP_KS_NUM), UDiv((uint32_t)PRM(EVP_KS_RISK_SCALE) * risk, uroom) + (uint32_t)PRM(EVP_KS_BIAS));
	if (shelterBest < v)
		shelterBest = v;
	return v;
}

void Engine::KingShelter()
{
	for (int X = BOTTOM; X <= TOP; X++) {
		int K = KingSq[X];
		if (IsPadding(K))
			continue;  // both kings are assumed present (S8 10)
		RemoveControl(K);
		SetPc(K, EMPTY);
		uint32_t k0 = ShelterSquare(X, K);
		shelterBest = (uint32_t)PRM(EVP_KS_INIT);
		for (int j = 0; j < 8; j++)
			ShelterSquare(X, K + Delta(X, j));
		SetPc(K, X == BOTTOM ? KING_BOTTOM : KING_TOP);
		AddControl(K);
		uint32_t q = UDiv(PRM(EVP_KS_TOTAL_NUM), shelterBest + 2 * k0);
		if (X == BOTTOM)
			EvalSlot[2] = -(int32_t)q;
		else
			EvalSlot[2] = (int32_t)((uint32_t)EvalSlot[2] + q);
	}
}

// ---------------------------------------------------------------------------
// 9. KingEscape: slot 4
// ---------------------------------------------------------------------------
uint32_t Engine::Escape(int X, int s)
{
	int Y = 1 - X;
	uint32_t ymask = X == BOTTOM ? TopMask(s) : BottomMask(s);
	if ((ymask | TwinCount(Y, s)) != 0)
		return 0;
	int r = X == BOTTOM ? Row(s) : 8 - Row(s);
	int f = X == BOTTOM ? s % 10 - 1 : 8 - (s % 10 - 1);
	uint32_t e = (uint32_t)PRM(EVP_ESCAPE[r][f]);
	escapeBest = MaxU(escapeBest, e);
	return e;
}

void Engine::KingEscape()
{
	uint32_t contrib[2] = {0, 0};
	for (int X = BOTTOM; X <= TOP; X++) {
		int K = KingSq[X];
		if (IsPadding(K))
			continue;  // both kings are assumed present (S8 10)
		uint8_t xbit = X == BOTTOM ? SIDE_BOTTOM : SIDE_TOP;
		uint32_t e0 = Escape(X, K);
		escapeBest = 0;
		for (int j = 0; j < 8; j++) {
			int s = K + Delta(X, j);
			if ((Pc(s) & xbit) || (Pc(s) & WALL))
				continue;
			Escape(X, s);
		}
		contrib[X] = 2 * e0 + escapeBest;
	}
	EvalSlot[4] = (int32_t)(contrib[BOTTOM] - contrib[TOP]);
}

} // namespace st018
