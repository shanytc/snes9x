// S7: the twin threat maps and the mover limit.
#include "st018ai.h"

namespace st018 {

namespace {

// Perpendicular ray pair for a slide direction (4.5 Quiet).
void Perpendicular(int j, int &a, int &b)
{
	switch (j) {
	case J_FL: case J_BR: a = J_FR; b = J_BL; break;
	case J_FR: case J_BL: a = J_FL; b = J_BR; break;
	case J_F: case J_B: a = J_L; b = J_R; break;
	default: a = J_F; b = J_B; break;
	}
}

} // namespace

// ---------------------------------------------------------------------------
// 3. Mover limit
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// 4. The twin of side X
// ---------------------------------------------------------------------------
void Engine::TwinMark(int x)
{
	TwinMap[twinX][x] = ((uint32_t)twinKey << 8) + PRM(EVT_MARK_COUNT);
}

bool Engine::TwinOpen(int T) const
{
	return (Pc(T) & (twinX == BOTTOM ? 0xC0 : 0xA0)) == 0;
}

bool Engine::TwinEnemy(int T) const
{
	return (Pc(T) & (twinX == BOTTOM ? SIDE_TOP : SIDE_BOTTOM)) != 0;
}

// 4.3
bool Engine::TwinSafe(int T)
{
	if (Cnt(T, 1 - twinX) < PRM(EVT_THREAT_MIN))
		return true;
	return twinKey < MoverLimit(twinX, T, twinS);
}

// 4.2
void Engine::TwinRay(int T, int j)
{
	int Y = 1 - twinX;
	int e = Delta(twinX, j);
	int x = T;
	for (;;) {
		x += e;
		TwinMark(x);
		if (twinKey >= Xc(x, Y))
			return;
		uint8_t p = Pc(x);
		if (p == EMPTY)
			continue;
		if (p & WALL)
			return;
		int v = ContinueCode(p, e);
		if (v == 0)
			return;
		if (v == 1) {
			TwinMark(x + e);
			return;
		}
	}
}

// 4.5 Quiet(T)
void Engine::TwinQuiet(int T, int j)
{
	int X = twinX;
	TwinMark(twinS);
	if (twinKind == K_PB) {
		TwinMark(T + Delta(X, J_F));
		TwinMark(T + Delta(X, J_L));
		TwinMark(T + Delta(X, J_R));
		TwinMark(T + Delta(X, J_B));
	} else if (twinKind == K_PR) {
		TwinMark(T + Delta(X, J_FL));
		TwinMark(T + Delta(X, J_FR));
		TwinMark(T + Delta(X, J_BL));
		TwinMark(T + Delta(X, J_BR));
	}
	int a, b;
	Perpendicular(j, a, b);
	TwinRay(T, a);
	TwinRay(T, b);
}

// 4.5 Slide j
void Engine::TwinSlide(int j)
{
	int e = Delta(twinX, j);
	int T = twinS + e;
	while (Pc(T) == EMPTY) {
		if (TwinSafe(T))
			TwinQuiet(T, j);
		T += e;
	}
	if (TwinEnemy(T) && TwinSafe(T)) {
		TwinRay(T, j);
		TwinQuiet(T, j);
	}
}

// 4.6
void Engine::TwinKing()
{
	static const int kOrder[8] = {J_FL, J_F, J_FR, J_L, J_R, J_BL, J_B, J_BR};
	static const int kMarks[8][7] = {
		{J_FL, J_F, J_FR, J_L, J_BL, J_BR, -1},  // FL
		{J_FL, J_F, J_FR, J_B, -1},              // F
		{J_FL, J_F, J_FR, J_L, J_BL, J_BR, -1},  // FR (quirk: the FL list)
		{J_FL, J_L, J_R, J_BL, -1},              // L
		{J_FR, J_L, J_R, J_BR, -1},              // R
		{J_FL, J_FR, J_L, J_BL, J_B, J_BR, -1},  // BL
		{J_F, J_BL, J_B, J_BR, -1},              // B
		{J_FL, J_FR, J_R, J_BL, J_B, J_BR, -1},  // BR
	};
	int X = twinX;
	for (int j : kOrder) {
		int T = twinS + Delta(X, j);
		if (!TwinOpen(T))
			continue;
		if ((X == BOTTOM ? TopMask(T) : BottomMask(T)) != 0)
			continue;
		for (int i = 0; kMarks[j][i] >= 0; i++)
			TwinMark(T + Delta(X, kMarks[j][i]));
	}
}

// 4.7
void Engine::TwinDrops()
{
	int X = twinX, Y = 1 - X;
	auto d = [&](int j) { return Delta(X, j); };
	for (int t = 6; t >= 0; t--) {
		if (Hand[X][t] == 0)
			continue;
		twinKey = PRM(EVT_DROP_KEY[t]);
		int lo = 0, hi = 8;
		if (X == BOTTOM) {
			if (t == 0 || t == 1)
				lo = 1;
			else if (t == 2)
				lo = 2;
		} else {
			if (t == 0 || t == 1)
				hi = 7;
			else if (t == 2)
				hi = 6;
		}
		for (int row = lo; row <= hi; row++)
			for (int col = 0; col < 9; col++) {
				int T = SqCode(row, col);
				if (t == 0 && PawnFile[X][col + 1] != 0)
					continue;
				if (Pc(T) != EMPTY || !(Xc(T, Y) > twinKey))
					continue;
				switch (t) {
				case 0:
					TwinMark(T + d(J_F));
					break;
				case 1:
					TwinRay(T, J_F);
					break;
				case 2:
					TwinMark(T + d(J_N1));
					TwinMark(T + d(J_N2));
					break;
				case 3:
					for (int j : {J_FL, J_F, J_FR, J_BL, J_BR})
						TwinMark(T + d(j));
					break;
				case 4:
					for (int j : {J_FL, J_F, J_FR, J_L, J_R, J_B})
						TwinMark(T + d(j));
					break;
				case 5:
					for (int j : {J_FL, J_FR, J_BL, J_BR})
						TwinRay(T, j);
					break;
				case 6:
					for (int j : {J_L, J_R, J_B, J_F})
						TwinRay(T, j);
					break;
				}
			}
	}
}

// 4.1
void Engine::Twin(int X)
{
	twinX = X;
	auto d = [&](int j) { return Delta(X, j); };
	for (int c = 0; c < NSQ; c++)
		TwinMap[X][c] = (uint32_t)PRM(EVT_EMPTY_KEY) << 8;

	for (int c = SortedNext[X]; c != 0; c = SortedNext[c]) {
		if (PinClass(c, X) != 0)
			continue;
		int S = c;
		twinS = S;
		twinKey = Key(S);
		int k = KindOf(Pc(S));
		twinKind = (uint8_t)k;
		uint32_t saved[8];
		bool exclude = k == K_PB || k == K_PR;
		if (exclude)
			for (int j = 0; j < 8; j++)
				saved[j] = TwinMap[X][S + d(j)];

		switch (k) {
		case K_P: {
			int T = S + d(J_F);
			if (TwinOpen(T) && TwinSafe(T))
				TwinMark(T + d(J_F));
			break;
		}
		case K_L: {
			int T = S + d(J_F);
			while (Pc(T) == EMPTY)
				T += d(J_F);
			if (TwinEnemy(T) && TwinSafe(T))
				TwinRay(T, J_F);
			break;
		}
		case K_N:
			for (int j : {J_N1, J_N2}) {
				int T = S + d(j);
				if (TwinOpen(T) && TwinSafe(T)) {
					TwinMark(T + d(J_N1));
					TwinMark(T + d(J_N2));
				}
			}
			break;
		case K_S:
			for (int j : {J_FL, J_F, J_FR, J_BL, J_BR}) {
				int T = S + d(j);
				if (TwinOpen(T) && TwinSafe(T))
					for (int m : {J_FL, J_F, J_FR, J_BL, J_BR})
						TwinMark(T + d(m));
			}
			break;
		case K_PP: case K_PL: case K_PN: case K_PS: case K_G: {
			static const int kSteps[6] = {J_FL, J_F, J_FR, J_L, J_R, J_B};
			static const int kMarks[6][5] = {
				{J_FL, J_F, J_FR, J_L, -1},  // FL
				{J_FL, J_F, J_B, -1},        // F (quirk: T+FR not marked, T+B = S is)
				{J_FL, J_F, J_FR, J_R, -1},  // FR
				{J_FL, J_L, J_B, -1},        // L
				{J_FR, J_R, J_B, -1},        // R
				{J_L, J_R, J_B, -1},         // B
			};
			for (int i = 0; i < 6; i++) {
				int T = S + d(kSteps[i]);
				if (TwinOpen(T) && TwinSafe(T))
					for (int m = 0; kMarks[i][m] >= 0; m++)
						TwinMark(T + d(kMarks[i][m]));
			}
			break;
		}
		case K_B:
			for (int j : {J_FL, J_FR, J_BL, J_BR})
				TwinSlide(j);
			break;
		case K_R:
			for (int j : {J_F, J_L, J_R, J_B})
				TwinSlide(j);
			break;
		case K_PB:
			for (int j : {J_FL, J_FR, J_BL, J_BR})
				TwinSlide(j);
			for (int j : {J_F, J_L, J_R, J_B}) {
				int T = S + d(j);
				if (!(TwinOpen(T) && TwinSafe(T)))
					continue;
				for (int m : {J_F, J_L, J_R, J_B})
					TwinMark(T + d(m));
				for (int r : {J_FL, J_FR, J_BL, J_BR})
					TwinRay(T, r);
			}
			break;
		case K_PR: {
			// Dragon steps: always-marks, then marks that need an occupied square next to S.
			struct DragonStep {
				int j, a1, a2, c1, occ1, c2, occ2;
			};
			static const DragonStep kSteps[4] = {
				{J_FL, J_FL, J_BR, J_FR, J_F, J_BL, J_L},
				{J_FR, J_FR, J_BL, J_FL, J_F, J_BR, J_R},
				{J_BL, J_FR, J_BL, J_BR, J_B, J_FL, J_L},
				{J_BR, J_FL, J_BR, J_BL, J_B, J_FR, J_R},
			};
			for (int j : {J_F, J_L, J_R, J_B})
				TwinSlide(j);
			for (const DragonStep &ds : kSteps) {
				int T = S + d(ds.j);
				if (!(TwinOpen(T) && TwinSafe(T)))
					continue;
				TwinMark(T + d(ds.a1));
				TwinMark(T + d(ds.a2));
				if (Pc(S + d(ds.occ1)) != EMPTY)
					TwinMark(T + d(ds.c1));
				if (Pc(S + d(ds.occ2)) != EMPTY)
					TwinMark(T + d(ds.c2));
				for (int r : {J_F, J_L, J_R, J_B})
					TwinRay(T, r);
			}
			break;
		}
		case K_K:
			TwinKing();
			break;
		default:
			break;
		}

		if (exclude)
			for (int j = 0; j < 8; j++)
				TwinMap[X][S + d(j)] = saved[j];
	}
	TwinDrops();
}

} // namespace st018
