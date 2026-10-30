/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

// The ST018's built-in shogi AI, for Native without a firmware dump: our engine (st018ai/, written from a
// description of the chip's behaviour, with numbers of our own) behind the chip's byte protocol.

// the engine, as one translation unit
#include "st018ai/params.cpp"
#include "st018ai/s1_request.cpp"
#include "st018ai/s2_board.cpp"
#include "st018ai/s3_movegen.cpp"
#include "st018ai/s4_mate.cpp"
#include "st018ai/s5_search.cpp"
#include "st018ai/s6_eval.cpp"
#include "st018ai/s7_twins.cpp"
#include "st018ai/s8_pieces.cpp"

#include <string.h>
#include "snes9x.h"
#include "st018.h"

namespace
{
#include "st018ai/params_ours.h"

enum { AI_COMMAND, AI_IN, AI_OUT, AI_HANDSHAKE };

// The protocol's state, all bytes. It lives in the chip's RAM block, so savestates carry it.
struct AiState
{
	uint8	magic[4];
	uint8	phase, cmd, in_left, in_pos;
	uint8	out_len, out_pos, poll, line_len;
	uint8	in[2];					// B1/B2's level and seed, AB's byte
	uint8	move[2];				// the last think's move: from, to
	uint8	position[97];			// the last upload
	uint8	line[255];				// the last mate problem's line: from/to pairs, then 0, 0
	uint8	out[255];				// what the CPU is reading out
};
static_assert(sizeof(AiState) <= 0x4000, "the chip's RAM block");

const uint8	kMagic[4] = { 'S', '1', '8', 'A' };

// one set of numbers per level (fitted on that level's games); [0] also answers the level-0 requests
std::unique_ptr<st018::Params>			params[5];
std::unique_ptr<st018::EngineArenas>	arenas;

const st018::Params &ParamsFor (int level)
{
	return (*params[level < 1 ? 0 : level > 5 ? 4 : level - 1]);
}

void Reset (AiState &a)
{
	memset(&a, 0, sizeof(a));
	memcpy(a.magic, kMagic, sizeof(kMagic));
}

void Reply (S9xST018Bus *b, uint8 v)
{
	b->armtocpu_data = v;
	b->armtocpu_ready = 1;
}

void Out (AiState &a, const uint8 *data, int n)
{
	memcpy(a.out, data, n);
	a.out_len = (uint8) n;
	a.out_pos = 0;
	a.phase = n ? AI_OUT : AI_COMMAND;
}

// One engine request on the last upload: the result word, the move or the line kept as the chip keeps them.
uint32 Call (AiState &a, uint32 mode, int level, uint32 seed)
{
	if (!arenas)
		arenas.reset(new st018::EngineArenas());
	std::unique_ptr<st018::Engine>	e(new st018::Engine(ParamsFor(level), arenas.get()));
	e->Upload(a.position);
	const uint32	r = e->EngineCall(mode, level > 10 ? 10 : level, seed);
	if ((mode & ~1u) == 0)
	{
		const uint16	m = e->EncodeMove(r);
		a.move[0] = (uint8) (m >> 8);
		a.move[1] = (uint8) m;
	}
	else if ((mode & ~1u) == 2)
	{
		a.line_len = 0;
		for (uint32 m : e->Line)
		{
			if (a.line_len + 2 > (int) sizeof(a.line))
				break;
			const uint16	w = e->EncodeMove(m);
			a.line[a.line_len++] = (uint8) (w >> 8);
			a.line[a.line_len++] = (uint8) w;
		}
	}
	return (r);
}

// A command byte: accepted (E0) and served, or unknown (EE). The game uses F1, F2, AA, B2, AD and B3-B5.
void Command (AiState &a, S9xST018Bus *b, uint8 cmd)
{
	a.cmd = cmd;
	switch (cmd)
	{
		case 0xaa:	// upload the position
		case 0xb1:	// think for BOTTOM / TOP: level, seed
		case 0xb2:
		case 0xab:	// the poll answer
			Reply(b, 0xe0);
			a.phase = AI_IN;
			a.in_left = (cmd == 0xaa) ? 97 : (cmd == 0xab) ? 1 : 2;
			a.in_pos = 0;
			break;
		case 0xa8:	// think at level 1, the command byte for the seed
		case 0xa9:
			Reply(b, 0xe0);
			Call(a, cmd & 1, 1, cmd);
			b->signal = 1;
			break;
		case 0xad:	// the last think's move
			Reply(b, 0xe0);
			Out(a, a.move, 2);
			break;
		case 0xb3:	// has a legal move, in check: BOTTOM, TOP
		case 0xb4:
		case 0xb5:
		case 0xb6:
		{
			Reply(b, 0xe0);
			const uint8	r = (uint8) Call(a, 4 + (cmd - 0xb3), 0, 0);
			Out(a, &r, 1);
			break;
		}
		case 0xae:	// mate problem for BOTTOM / TOP
		case 0xb7:
			Reply(b, 0xe0);
			Call(a, (cmd == 0xb7) ? 3 : 2, 0, 0);
			b->signal = 1;
			break;
		case 0xaf:	// the line's byte length
		{
			Reply(b, 0xe0);
			const uint8	n[2] = { a.line_len, 0 };
			Out(a, n, 2);
			break;
		}
		case 0xb0:	// the line
			Reply(b, 0xe0);
			Out(a, a.line, a.line_len);
			break;
		case 0xac:	// the chip state: never searching, a think finishes at once
		{
			Reply(b, 0xe0);
			const uint8	idle = 0xe0;
			Out(a, &idle, 1);
			break;
		}
		case 0xa0:	// restart
			Reply(b, 0xe0);
			Reset(a);
			break;
		case 0xa1:	// handshake tests: the CPU sends 1
		case 0xa2:
			Reply(b, 0xe0);
			a.phase = AI_HANDSHAKE;
			break;
		case 0xf1:	// self-tests: passed, then the chip restarts
		case 0xf2:
			Reply(b, 0x00);
			Reset(a);
			break;
		default:
			Reply(b, 0xee);
			break;
	}
}
} // namespace

bool8 S9xST018AiInit (void)
{
	if (params[0])
		return (TRUE);
	std::unique_ptr<st018::Params>	sets[5];
	for (int lv = 0; lv < 5; lv++)
	{
		std::string	text;
		for (const char *const *p = kST018AiParams[lv]; *p; p++)
			text += *p;
		sets[lv].reset(new st018::Params());
		std::string	err;
		if (!sets[lv]->LoadText(text.c_str(), err))
			return (FALSE);
	}
	for (int lv = 0; lv < 5; lv++)
		params[lv] = std::move(sets[lv]);
	return (TRUE);
}

void S9xST018AiReset (uint8 *ram)
{
	Reset(*(AiState *) ram);
}

void S9xST018AiTake (S9xST018Bus *b, uint8 *ram)
{
	AiState	&a = *(AiState *) ram;
	if (memcmp(a.magic, kMagic, sizeof(kMagic)))
		Reset(a);		// a state the firmware saved: the protocol starts over
	const uint8	byte = b->cputoarm_data;
	b->cputoarm_ready = 0;

	switch (a.phase)
	{
		case AI_IN:
			// each byte in is answered with the count still to come
			if (a.cmd == 0xaa)
				a.position[a.in_pos] = byte;
			else
				a.in[a.in_pos] = byte;
			a.in_pos++;
			Reply(b, --a.in_left);
			if (a.in_left)
				break;
			a.phase = AI_COMMAND;
			if (a.cmd == 0xb1 || a.cmd == 0xb2)
			{
				Call(a, a.cmd & 1 ? 0 : 1, a.in[0], a.in[1]);
				b->signal = 1;
			}
			else if (a.cmd == 0xab)
				a.poll = a.in[0];
			break;
		case AI_OUT:
			// the CPU sends the count still to come, this byte included; any other ends the transfer
			if (byte != a.out_len - a.out_pos)
			{
				Reply(b, 0xee);
				a.phase = AI_COMMAND;
				break;
			}
			Reply(b, a.out[a.out_pos++]);
			if (a.out_pos == a.out_len)
				a.phase = AI_COMMAND;
			break;
		case AI_HANDSHAKE:
			Reply(b, (byte == 1) ? ((a.cmd == 0xa1) ? 4 : 5) : 0xee);
			a.phase = AI_COMMAND;
			break;
		default:
			Command(a, b, byte);
			break;
	}
}

#ifdef ST018_LAB
// The lab's swap of the built-in numbers for a parameter file's, at every level.
bool8 S9xST018AiLabParams (const char *path)
{
	std::unique_ptr<st018::Params>	p(new st018::Params());
	std::string	err;
	if (!p->Load(path, err))
		return (FALSE);
	for (int lv = 0; lv < 5; lv++)
		params[lv].reset(new st018::Params(*p));
	return (TRUE);
}
#endif
