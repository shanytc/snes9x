// S3: legal move generation for BOTTOM (exact order), evasions, drops, PollAbort.
#include "st018ai.h"

namespace st018 {

namespace {

// One generation step: direction j, step or slide, emission rule.
struct GenStep {
	int8_t j;
	bool slide;
	uint8_t rule;
};

struct GenList {
	int n;
	GenStep s[8];
};


// S3 2.1 board moves, by kind (K handled separately).
const GenList kBoardMoves[16] = {
	{1, {{J_F, STEP, R_PROMO_ONLY}}},                                                        // P
	{6, {{J_FL, STEP, R_PLAIN}, {J_F, STEP, R_PLAIN}, {J_B, STEP, R_PLAIN},
		{J_FR, STEP, R_PLAIN}, {J_L, STEP, R_PLAIN}, {J_R, STEP, R_PLAIN}}},             // +P
	{1, {{J_F, SLIDE, R_DEEP2}}},                                                            // L
	{6, {{J_FL, STEP, R_PLAIN}, {J_F, STEP, R_PLAIN}, {J_B, STEP, R_PLAIN},
		{J_FR, STEP, R_PLAIN}, {J_L, STEP, R_PLAIN}, {J_R, STEP, R_PLAIN}}},             // +L
	{2, {{J_N1, STEP, R_DEEP2}, {J_N2, STEP, R_DEEP2}}},                                     // N
	{6, {{J_FL, STEP, R_PLAIN}, {J_F, STEP, R_PLAIN}, {J_B, STEP, R_PLAIN},
		{J_FR, STEP, R_PLAIN}, {J_L, STEP, R_PLAIN}, {J_R, STEP, R_PLAIN}}},             // +N
	{5, {{J_FL, STEP, R_OPT}, {J_BR, STEP, R_OPT}, {J_F, STEP, R_OPT},
		{J_FR, STEP, R_OPT}, {J_BL, STEP, R_OPT}}},                                       // S
	{6, {{J_FL, STEP, R_PLAIN}, {J_F, STEP, R_PLAIN}, {J_B, STEP, R_PLAIN},
		{J_FR, STEP, R_PLAIN}, {J_L, STEP, R_PLAIN}, {J_R, STEP, R_PLAIN}}},             // +S
	{6, {{J_FL, STEP, R_PLAIN}, {J_F, STEP, R_PLAIN}, {J_B, STEP, R_PLAIN},
		{J_FR, STEP, R_PLAIN}, {J_L, STEP, R_PLAIN}, {J_R, STEP, R_PLAIN}}},             // G
	{0, {}},                                                                                 // 9
	{4, {{J_FL, SLIDE, R_PROMO_ONLY}, {J_BR, SLIDE, R_PROMO_ONLY},
		{J_FR, SLIDE, R_PROMO_ONLY}, {J_BL, SLIDE, R_PROMO_ONLY}}},                       // B
	{8, {{J_F, STEP, R_PLAIN}, {J_B, STEP, R_PLAIN}, {J_L, STEP, R_PLAIN}, {J_R, STEP, R_PLAIN},
		{J_FL, SLIDE, R_PLAIN}, {J_BR, SLIDE, R_PLAIN}, {J_FR, SLIDE, R_PLAIN},
		{J_BL, SLIDE, R_PLAIN}}},                                                         // +B
	{4, {{J_F, SLIDE, R_PROMO_ONLY}, {J_B, SLIDE, R_PROMO_ONLY},
		{J_L, SLIDE, R_PROMO_ONLY}, {J_R, SLIDE, R_PROMO_ONLY}}},                         // R
	{8, {{J_FL, STEP, R_PLAIN}, {J_BR, STEP, R_PLAIN}, {J_FR, STEP, R_PLAIN}, {J_BL, STEP, R_PLAIN},
		{J_F, SLIDE, R_PLAIN}, {J_B, SLIDE, R_PLAIN}, {J_L, SLIDE, R_PLAIN},
		{J_R, SLIDE, R_PLAIN}}},                                                          // +R
	{0, {}},                                                                                 // K (special)
	{0, {}},                                                                                 // 15
};

// S3 4.4 move interpositions, by kind (directions differ from 2.1).
const GenList kInterpose[16] = {
	{1, {{J_F, STEP, R_DEEP1}}},                                                             // P
	{6, {{J_FL, STEP, R_PLAIN}, {J_F, STEP, R_PLAIN}, {J_FR, STEP, R_PLAIN},
		{J_L, STEP, R_PLAIN}, {J_R, STEP, R_PLAIN}, {J_B, STEP, R_PLAIN}}},              // +P
	{1, {{J_F, SLIDE, R_DEEP1}}},                                                            // L
	{6, {{J_FL, STEP, R_PLAIN}, {J_F, STEP, R_PLAIN}, {J_FR, STEP, R_PLAIN},
		{J_L, STEP, R_PLAIN}, {J_R, STEP, R_PLAIN}, {J_B, STEP, R_PLAIN}}},              // +L
	{2, {{J_N1, STEP, R_DEEP2}, {J_N2, STEP, R_DEEP2}}},                                     // N
	{6, {{J_FL, STEP, R_PLAIN}, {J_F, STEP, R_PLAIN}, {J_FR, STEP, R_PLAIN},
		{J_L, STEP, R_PLAIN}, {J_R, STEP, R_PLAIN}, {J_B, STEP, R_PLAIN}}},              // +N
	{5, {{J_FL, STEP, R_OPT}, {J_F, STEP, R_OPT}, {J_FR, STEP, R_OPT},
		{J_BL, STEP, R_OPT}, {J_BR, STEP, R_OPT}}},                                       // S
	{6, {{J_FL, STEP, R_PLAIN}, {J_F, STEP, R_PLAIN}, {J_FR, STEP, R_PLAIN},
		{J_L, STEP, R_PLAIN}, {J_R, STEP, R_PLAIN}, {J_B, STEP, R_PLAIN}}},              // +S
	{6, {{J_FL, STEP, R_PLAIN}, {J_F, STEP, R_PLAIN}, {J_FR, STEP, R_PLAIN},
		{J_L, STEP, R_PLAIN}, {J_R, STEP, R_PLAIN}, {J_B, STEP, R_PLAIN}}},              // G
	{0, {}},                                                                                 // 9
	{4, {{J_FL, SLIDE, R_OPT}, {J_FR, SLIDE, R_OPT}, {J_BL, SLIDE, R_OPT}, {J_BR, SLIDE, R_OPT}}}, // B
	{8, {{J_FL, SLIDE, R_PLAIN}, {J_FR, SLIDE, R_PLAIN}, {J_BL, SLIDE, R_PLAIN}, {J_BR, SLIDE, R_PLAIN},
		{J_F, STEP, R_PLAIN}, {J_L, STEP, R_PLAIN}, {J_R, STEP, R_PLAIN}, {J_B, STEP, R_PLAIN}}}, // +B
	{4, {{J_F, SLIDE, R_OPT}, {J_L, SLIDE, R_OPT}, {J_R, SLIDE, R_OPT}, {J_B, SLIDE, R_OPT}}},    // R
	{8, {{J_F, SLIDE, R_PLAIN}, {J_L, SLIDE, R_PLAIN}, {J_R, SLIDE, R_PLAIN}, {J_B, SLIDE, R_PLAIN},
		{J_FL, STEP, R_PLAIN}, {J_FR, STEP, R_PLAIN}, {J_BL, STEP, R_PLAIN}, {J_BR, STEP, R_PLAIN}}}, // +R
	{0, {}},                                                                                 // K
	{0, {}},                                                                                 // 15
};

const int kKingOrder[8] = {J_FL, J_F, J_FR, J_L, J_R, J_BL, J_B, J_BR};


} // namespace

// S3 1.4
int Engine::EmitRule(int p, int rule, int f, int t)
{
	switch (rule) {
	case R_PLAIN:
		return Emit(p, f, t, 0);
	case R_PROMO_ONLY:
		return Emit(p, f, t, (InZone(f) || InZone(t)) ? 1 : 0);
	case R_OPT:
		if (InZone(f) || InZone(t))
			p = Emit(p, f, t, 1);
		return Emit(p, f, t, 0);
	case R_DEEP2: {
		int r = Row(t);
		if (r <= 2)
			p = Emit(p, f, t, 1);
		if (r >= 2)
			p = Emit(p, f, t, 0);
		return p;
	}
	case R_DEEP1: {
		int r = Row(t);
		if (r <= 2)
			p = Emit(p, f, t, 1);
		if (r >= 1)
			p = Emit(p, f, t, 0);
		return p;
	}
	}
	return p;
}

int Engine::FirstNonEmpty(int c, int e) const
{
	int t = c + e;
	while (Pc(t) == EMPTY)
		t += e;
	return t;
}

// S3 2
int Engine::GenerateMoves(int p)
{
	PollAbort();
	AnalyseChecks();
	CheckStatus();
	if (CheckerSq != 0)
		return GenerateEvasions(p);
	for (int c = Next[0]; c >= 21; c = Next[c])
		p = GenPieceMoves(c, p);
	return GenerateDrops(p);
}

// S3 2.1 / 2.2
int Engine::GenPieceMoves(int c, int p)
{
	int k = KindOf(Pc(c));
	uint8_t v = Lane(PinLine[c], 1);
	if (k == K_K) {
		if (v != 0)
			return p;
		for (int j : kKingOrder) {
			int t = c + D[j];
			if (Available(Pc(t)) && TopMask(t) == 0)
				p = Emit(p, c, t, 0);
		}
		return p;
	}
	const GenList &gl = kBoardMoves[k];
	for (int i = 0; i < gl.n; i++) {
		const GenStep &gs = gl.s[i];
		if (!OnLine(gs.j, v))
			continue;
		int e = D[gs.j];
		if (!gs.slide) {
			int t = c + e;
			if (Available(Pc(t)))
				p = EmitRule(p, gs.rule, c, t);
			continue;
		}
		int t = c + e;
		while (Pc(t) == EMPTY) {
			p = EmitRule(p, gs.rule, c, t);
			t += e;
		}
		if (Pc(t) & SIDE_TOP)
			p = EmitRule(p, gs.rule, c, t);
	}
	return p;
}

// S3 3
int Engine::GenerateDrops(int p)
{
	static const int kFirstRow[7] = {1, 1, 2, 0, 0, 0, 0};  // P L N S G B R
	for (int type = 0; type < 7; type++) {
		if (Hand[BOTTOM][type] == 0)
			continue;
		for (int row = kFirstRow[type]; row < 9; row++)
			for (int col = 0; col < 9; col++) {
				int s = SqCode(row, col);
				if (type == 0 && PawnFile[BOTTOM][col + 1] != 0)
					continue;
				if (Pc(s) == EMPTY)
					p = Emit(p, type, s, 0);
			}
	}
	return p;
}

// S3 4
int Engine::GenerateEvasions(int p)
{
	if (CheckerSq == -1)
		return KingEvasions(p);
	if (CheckStep == 0) {
		p = CheckerCaptures(p);
		return KingEvasions(p);
	}
	p = CheckerCaptures(p);
	p = KingEvasions(p);
	p = DropInterpositions(p);
	return MoveInterpositions(p);
}

// S3 4.1
int Engine::CheckerCaptures(int p)
{
	static const int kSilver[5] = {J_FL, J_F, J_FR, J_BL, J_BR};
	static const int kGold[6] = {J_FL, J_F, J_FR, J_L, J_R, J_B};
	static const int kDiag[4] = {J_FL, J_FR, J_BL, J_BR};
	static const int kOrth[4] = {J_F, J_L, J_R, J_B};
	int C = CheckerSq;
	auto stepHits = [&](int c, const int *js, int n) {
		for (int i = 0; i < n; i++)
			if (c + D[js[i]] == C)
				return true;
		return false;
	};
	auto rayHits = [&](int c, const int *js, int n) {
		for (int i = 0; i < n; i++)
			if (FirstNonEmpty(c, D[js[i]]) == C)
				return true;
		return false;
	};
	for (int c = Next[0]; c >= 21; c = Next[c]) {
		if (Lane(PinLine[c], 1) != 0)
			continue;
		int k = KindOf(Pc(c));
		switch (k) {
		case K_P:
			if (c + D[J_F] == C)
				p = EmitRule(p, R_DEEP1, c, C);
			break;
		case K_L:
			if (FirstNonEmpty(c, D[J_F]) == C)
				p = EmitRule(p, R_DEEP1, c, C);
			break;
		case K_N:
			if (c + D[J_N1] == C || c + D[J_N2] == C)
				p = EmitRule(p, R_DEEP2, c, C);
			break;
		case K_S:
			if (stepHits(c, kSilver, 5))
				p = EmitRule(p, R_OPT, c, C);
			break;
		case K_PP: case K_PL: case K_PN: case K_PS: case K_G:
			if (stepHits(c, kGold, 6))
				p = EmitRule(p, R_PLAIN, c, C);
			break;
		case K_B:
			if (rayHits(c, kDiag, 4))
				p = EmitRule(p, R_OPT, c, C);
			break;
		case K_R:
			if (rayHits(c, kOrth, 4))
				p = EmitRule(p, R_OPT, c, C);
			break;
		case K_PB:
			if (rayHits(c, kDiag, 4) || stepHits(c, kOrth, 4))
				p = EmitRule(p, R_PLAIN, c, C);
			break;
		case K_PR:
			if (rayHits(c, kOrth, 4) || stepHits(c, kDiag, 4))
				p = EmitRule(p, R_PLAIN, c, C);
			break;
		default:
			break;  // K skipped (9, 15 never occur)
		}
	}
	return p;
}

// S3 4.2
int Engine::KingEvasions(int p)
{
	int K = KingSq[BOTTOM];
	for (int j = 0; j < 8; j++) {
		int t = K + D[j];
		if (SlideAtk[K] & (1u << (16 + 7 - j)))
			continue;
		if (!Available(Pc(t)))
			continue;
		if (TopMask(t) != 0)
			continue;
		p = Emit(p, K, t, 0);
	}
	return p;
}

// S3 4.3
int Engine::DropInterpositions(int p)
{
	int K = KingSq[BOTTOM];
	int e = -CheckStep;
	const uint8_t *h = Hand[BOTTOM];
	for (int s = K + e; Pc(s) == EMPTY; s += e) {
		int r = Row(s);
		if (r >= 1) {
			if (PawnFile[BOTTOM][s % 10] == 0 && h[0] != 0)
				p = Emit(p, 0, s, 0);
			if (h[1] != 0)
				p = Emit(p, 1, s, 0);
			if (r >= 2 && h[2] != 0)
				p = Emit(p, 2, s, 0);
		}
		for (int t = 3; t < 7; t++)
			if (h[t] != 0)
				p = Emit(p, t, s, 0);
	}
	return p;
}

// S3 4.4
int Engine::MoveInterpositions(int p)
{
	int K = KingSq[BOTTOM];
	int e = -CheckStep;
	for (int c = 0; c < NSQ; c++)
		SquareScratch[c] = 0;
	for (int s = K + e; Pc(s) == EMPTY; s += e)
		SquareScratch[s] = 1;

	for (int c = Next[0]; c >= 21; c = Next[c]) {
		if (Lane(PinLine[c], 1) != 0)
			continue;
		int k = KindOf(Pc(c));
		if (k == K_K)
			continue;
		const GenList &gl = kInterpose[k];
		for (int i = 0; i < gl.n; i++) {
			const GenStep &gs = gl.s[i];
			int d = D[gs.j];
			if (!gs.slide) {
				if (SquareScratch[c + d] != 0)
					p = EmitRule(p, gs.rule, c, c + d);
				continue;
			}
			for (int t = c + d;; t += d) {
				if (SquareScratch[t] != 0) {
					p = EmitRule(p, gs.rule, c, t);
					break;
				}
				if (Pc(t) != EMPTY)
					break;
			}
		}
	}
	return p;
}

// S3 6
void Engine::PollAbort()
{
	if (Mode >= 4)
		return;
	uint8_t v = BusyPoll();
	if (v != 1)
		return;
	MoveArea[0] = 0;
	throw EngineAbort();
}

// The test driver never delivers a CPU byte during a request: the poll byte stands.
uint8_t Engine::BusyPoll()
{
	return PollByte;
}

} // namespace st018
