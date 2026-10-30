// S1: the engine call, the think flow, the mate-problem mode, EncodeMove. S3 7: the frame.
#include "st018ai.h"

#include <cstring>

namespace st018 {

void Engine::Upload(const uint8_t bytes[97])
{
	std::memcpy(upload, bytes, 97);
}

// S3 7: EngineCall + EngineFrame
uint32_t Engine::EngineCall(uint32_t mode, int level, uint32_t randomIndex)
{
	Mode = mode;
	Level = level;
	RandomIndex = randomIndex;
	PollByte = 0;
	SearchPhase = 0;
	BestMove = 0;
	RootMove = 0;
	uint32_t r;
	try {
		r = EngineEntry();
	} catch (const EngineAbort &) {
		Line.assign(1, 0);  // the abort stores 0 at the list/result area start
		r = 0;
	}
	SearchPhase = 0;
	return r;
}

// S1 "The engine call"
uint32_t Engine::EngineEntry()
{
	LoadPosition();
	if (Mode & 1)
		FlipPosition();
	InitAttackState();
	switch (Mode & ~1u) {
	case 0:
		return Think();
	case 2:
		MateProblem();
		return 0;
	case 4:
		ListStart = 0;
		ListEnd = GenerateMoves(ListStart);
		return ListEnd > ListStart ? 1 : 0;
	case 6:
		return TopMask(KingSq[BOTTOM]) != 0 ? 1 : 0;
	default:
		return 0;
	}
}

// S1 "Think (mode 0)"
uint32_t Engine::Think()
{
	ListStart = 0;
	ListEnd = GenerateMoves(ListStart);
	if (trace && !trace->light) {
		trace->haveList = true;
		trace->list.clear();
		for (int i = ListStart; i < ListEnd; i++)
			trace->list.push_back(EncodeMove(MoveArea[i]));
	}
	int n = ListEnd - ListStart;
	if (n == 0) {
		ResultScore = PRM(S1_SCORE_NO_MOVE);
		return 0;
	}
	if (n == 1) {
		ResultScore = PRM(S1_SCORE_ONLY_MOVE);
		return MoveArea[ListStart];
	}
	DepthLeft = PRM(QS_MAX_DEPTH);
	SearchPhase = 1;
	uint32_t m = QuickSearch();
	if (trace) {
		trace->haveQuick = true;
		trace->quick = EncodeMove(m);
	}
	if (m != 0) {
		ResultScore = PRM(S1_SCORE_QUICK);
		return m;
	}
	SearchPhase = 2;
	m = MainSearch();
	ResultScore = BestScore;
	return m;
}

// S1 mode 2: solve a mate problem, then play the line out (S4 11).
void Engine::MateProblem()
{
	Line.clear();
	ListStart = 0;
	InterposeBudget() = PRM(S1_TSUME_LIMIT);
	int32_t found = 0;
	uint32_t attack = 0;
	for (int32_t d = 1; d <= PRM(S1_TSUME_MAX_DEPTH); d += 2) {
		DepthLeft = d;
		MateResult r = MateAttack();
		if (r.v != 0) {
			found = d;
			attack = r.m;
			break;
		}
	}
	if (found == 0) {
		Line.push_back(0);
		return;
	}
	DepthLeft = found;
	ListStart = 0;
	for (;;) {
		Line.push_back(attack);
		if (attack == 0)
			break;
		uint32_t undo = 0;
		MakeMove(attack, undo);
		MateResult d = MateDefend();
		Line.push_back(d.m);
		if (d.m == 0)
			break;
		uint32_t undoTop = 0;
		MakeMoveTop(d.m, undoTop);
		MateResult a = MateAttack();
		attack = a.v != 0 ? a.m : 0;
	}
}

// S1 EncodeMove
uint16_t Engine::EncodeMove(uint32_t m) const
{
	if (m == 0)
		return 0;
	int from = MvFrom(m), to = MvTo(m);
	if (Mode & 1) {
		if (from >= 8)
			from = 130 - from;
		to = 130 - to;
	}
	return (uint16_t)(from << 8 | to | MvPromo(m) << 7);
}

} // namespace st018
