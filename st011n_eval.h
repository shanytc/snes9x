/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

// The native ST011's evaluation, commands $03 and $0F (the CPU's search calls them at its
// leaves): a chain of passes over the position, each leaving maps and scores in the RAM.
// Included once, inside st011n.cpp's unnamed namespace.

// LD A; LD B; LD TR, then INC A|A->DP; DEC B|TR->MEM; JNZB for each word: n words from `base` get `v`
inline void Fill (uint32 base, uint32 n, uint16 v)
{
	c += 3;
	for (uint32 w = base; w < base + n; w++)
	{
		c += 2; WrW(w, v);
		c += 1;
	}
	s.tr = v;
}

// 00F8 ($0F only): the position turned round: the board mirrored through its centre with the colours swapped ($60),
// the hands swapped, the kings' squares mirrored
void Flip (void)
{
	c += 1 + 2;
	s.rp = 0x6d;
	for (s.a = 0x15; s.a != 0x41; )
	{
		c += 4;
		uint16	x = RdW(s.a);
		if (!(x & 0x8000))
		{
			c += 1;
			if (x) { c += 2; x ^= 0x60; }
			s.tr = x;
			c += 5;
			uint16	y = RdW(s.rp);
			if (y) { c += 2; y ^= 0x60; }
			c += 1; WrW(s.rp, s.tr);
			c += 2; WrW(s.a, y);
			s.b = y;
		}
		c += 4;
		s.a++;
		s.rp--;
	}
	c += 4;
	s.b = RdW(0x41);
	if (s.b)
	{
		c += 2;
		s.b ^= 0x60;
		c += 1; WrW(0x41, s.b);
	}
	c += 3;
	s.a = 0x89; s.rp = 0x91;
	for (s.b = 7; s.b; s.b--)
	{
		s.k = RdW(s.a);
		s.l = RdW(s.rp);
		c += 5; WrW(s.rp, s.k);
		c += 2; WrW(s.a, s.l);
		c += 1;
		s.a--; s.rp--;
	}
	s.a = (uint16) (0x82 - RdW(0x93));
	s.b = (uint16) (0x82 - RdW(0x94));
	c += 7; WrW(0x94, s.a);
	c += 2; WrW(0x93, s.b);
}

// The king-safety terms of 017E: each square round a king has a value (its distance from the board's edge, $6C2 +
// square); the squares a king covers take the data ROM's value for it (tables $184, $16A, $177 by ring), and the
// sum of the changes, times 25 for the outer ring and 40 for the inner ones, goes into word $98 (black's negated).
inline void RingSquare (int off, uint16 tbl)
{
	const uint32	w = (uint32) (0x6c2 + s.trb + off);
	c += 7;
	const uint16	old = RdW(w);
	s.tr = old;
	s.a = Rom((uint32) (tbl + old));
	c += 1; WrW(w, s.a);
	c += 3;
	s.k = (uint16) (s.a - old + s.k);
}

// K times L, as the multiplier's low word N, then back down a bit (ADD N; SHR1)
inline uint16 Scaled (void)
{
	const uint16	n = (uint16) ((int32) (int16) s.k * (int16) s.l << 1);
	return ((uint16) ((n >> 1) | (n & 0x8000)));
}

void KingRings (void)
{
	static const uint8	kEdge[10] = { 0, 2, 4, 5, 5, 5, 5, 5, 4, 2 }, kInner[10] = { 0, 3, 5, 6, 6, 6, 6, 6, 5, 3 };
	c += 1 + 1;
	s.a = 0x6d6;
	for (int row = 0; row < 9; row++)
	{
		const uint8	*v = (row == 0 || row == 8) ? kEdge : kInner;
		c += 1;
		for (int i = 0; i < 10; i++)
		{
			c += 2;
			WrW(s.a, v[i]);
			s.a++;
		}
		c += 1;
	}
	Fill(0x6c2, 21, 0);
	Fill(0x730, 21, 0);

	// black's king: the ring two ranks out, then the near ones
	c += 3;
	s.trb = RdW(0x93);
	s.k = 0;
	RingSquare(-21, 0x184); RingSquare(-20, 0x184); RingSquare(-19, 0x184);
	s.l = 0x19;
	c += 7;
	s.a = (uint16) -Scaled();
	c += 1; WrW(0x98, s.a);
	c += 1;
	s.k = 0;
	RingSquare(-11, 0x16a); RingSquare(-10, 0x16a); RingSquare(-9, 0x16a);
	RingSquare(-1, 0x177); RingSquare(1, 0x177); RingSquare(9, 0x177); RingSquare(10, 0x177); RingSquare(11, 0x177);
	s.l = 0x28;
	c += 8;
	s.a = (uint16) (-Scaled() + RdW(0x98));
	c += 1; WrW(0x98, s.a);

	// white's
	c += 3;
	s.trb = RdW(0x94);
	s.k = 0;
	RingSquare(21, 0x184); RingSquare(20, 0x184); RingSquare(19, 0x184);
	s.l = 0x19;
	c += 6;
	s.a = (uint16) (Scaled() + RdW(0x98));
	c += 1; WrW(0x98, s.a);
	c += 1;
	s.k = 0;
	RingSquare(11, 0x16a); RingSquare(10, 0x16a); RingSquare(9, 0x16a);
	RingSquare(1, 0x177); RingSquare(-1, 0x177); RingSquare(-9, 0x177); RingSquare(-10, 0x177); RingSquare(-11, 0x177);
	s.l = 0x28;
	c += 6;
	s.a = (uint16) (Scaled() + RdW(0x98));
	c += 1; WrW(0x98, s.a);
	c += 1;
}

// 038E / 03EF: from a king along `dir`: if the first piece is the king's own (`own`) and the next one is an enemy
// ranging piece `slider` (low two bits aside), the pinner's word in $1A4 and the pinned piece's in $9E get `l`
void PinLine (uint16 kingw, uint16 dir, uint16 own, uint16 slider, uint16 l)
{
	s.tr = dir; s.trb = slider; s.l = l;
	c += 3 + 1 + 3;
	s.a = RdW(kingw);
	do { c += 4; s.a = (uint16) (s.a + dir); } while (!RdW(s.a));
	c += 3;
	if (!(RdW(s.a) & own)) { c += 1; return; }
	c += 2;
	s.k = s.a;
	do { c += 4; s.a = (uint16) (s.a + dir); } while (!RdW(s.a));
	c += 4;
	if ((RdW(s.a) & 0xfc) != slider) { c += 1; return; }
	c += 4; WrW(0x1a4 + s.a, l);
	c += 4; WrW(0x9e + s.k, l);
	c += 1;
}

// 03AB / 040C: the same along the king's file towards the enemy's lance (`lance`), mark $40
void PinFile (uint16 kingw, uint16 dir, uint16 own, uint16 lance)
{
	s.tr = dir; s.trb = 0x38;
	c += 1 + 5;
	s.a = RdW(kingw);
	do { c += 4; s.a = (uint16) (s.a + dir); } while (!RdW(s.a));
	c += 3;
	if (!(RdW(s.a) & own)) { c += 1; return; }
	c += 2;
	s.k = s.a;
	do { c += 4; s.a = (uint16) (s.a + dir); } while (!RdW(s.a));
	c += 3;
	const uint16	v = RdW(s.a);
	if (v != lance)
	{
		c += 4;
		if ((v & 0xfc) != 0x38) { c += 1; return; }
	}
	c += 4; WrW(0x1a4 + s.a, 0x40);
	c += 4; WrW(0x9e + s.k, 0x40);
	c += 1;
}

// 0360 (black's king, white's pinners) and 03CD (white's king, black's): the pin marks, $20 for the 11 diagonal,
// $60 the 9 one, $80 the rank, $40 the file
void Pinners (bool white)
{
	const uint16	kingw = white ? 0x94 : 0x93, own = white ? 0x20 : 0x40;
	const uint16	bishop = white ? 0x54 : 0x34, rook = white ? 0x58 : 0x38;
	const int		sgn = white ? 1 : -1;
	c += 1;
	if (!white)
	{
		Fill(0x1a4, 0x83, 0);
		Fill(0x9e, 0x83, 0);
	}
	c += 4;
	if (!RdW(kingw)) { c += 1; return; }
	PinLine(kingw, (uint16) (11 * sgn), own, bishop, 0x20);
	PinFile(kingw, (uint16) (10 * sgn), own, white ? 0x44 : 0x24);
	PinLine(kingw, (uint16) (9 * sgn), own, bishop, 0x60);
	PinLine(kingw, (uint16) (1 * sgn), own, rook, 0x80);
	PinLine(kingw, (uint16) (-1 * sgn), own, rook, 0x80);
	PinLine(kingw, (uint16) (-9 * sgn), own, bishop, 0x60);
	PinLine(kingw, (uint16) (-10 * sgn), own, rook, 0x40);
	PinLine(kingw, (uint16) (-11 * sgn), own, bishop, 0x20);
	c += 1;
}

// ---- 042E: both sides' attacks: word $121 + square gets $80 for black, $8000 for white; $4B6 (black) or $433
// (white) + square ORs in the attacker's pinner bit (data ROM $1B1 by its mark in $1A4: 0, 1, 2, 4, 8)

enum { A_MARK = 1, A_RAY };
struct AOp { uint8 op; int8 arg; };

// one attacked square, A + off
inline void AttackMark (int off, bool white)
{
	const uint32	sq = (uint32) (s.a + off);
	c += 6; WrW(0x121 + sq, RdW(0x121 + sq) | (white ? 0x8000 : 0x0080));
	c += 6; WrW((white ? 0x433 : 0x4b6) + sq, RdW((white ? 0x433 : 0x4b6) + sq) | s.k);
}

// 0462 / 0484: a ray up to and including the first piece, one square past the enemy king
void AttackRay (uint16 dir, bool white)
{
	s.tr = dir;
	c += 2;
	for (;;)
	{
		c += 1;
		s.a = (uint16) (s.a + dir);
		AttackMark(0, white);
		c += 4;
		if (RdW(s.a))
			break;
	}
	c += 3;
	if (RdW(s.a) == (white ? 0x5c : 0x3c))
	{
		c += 1;
		s.a = (uint16) (s.a + dir);
		AttackMark(0, white);
	}
	c += 1;
	s.a = s.trb;
}

const AOp	aToWait[] = { { 0, 0 } };

const AOp	*kAttack[32];	// data ROM $191: black's 16 types, then white's, read from the dump

// FALSE: the chip went back to its command wait
bool AttackMaps (void)
{
	c += 1;
	Fill(0x121, 0x83, 0);
	Fill(0x433, 0x83, 0);
	Fill(0x4b6, 0x83, 0);
	c += 1;
	for (s.a = 0x15; s.a != 0x6e; )
	{
		c += 4;
		const uint16	piece = RdW(s.a);
		if (piece && !(c += 1, piece & 0x8000))
		{
			c += 14 + 9;
			s.trb = s.a;
			const uint16	pin = RdW(0x1a4 + s.a);
			s.k = Rom(0x1b1 + (uint16) (((int16) pin) >> 5));
			const int		idx = (piece & 0x3e) >> 1;
			s.tr = 0x191;
			const AOp		*p = kAttack[idx];
			if (p == aToWait)
				return (false);
			const bool		white = idx >= 16;
			for (; p->op; p++)
				if (p->op == A_MARK)
					AttackMark(p->arg, white);
				else
					AttackRay((uint16) (int16) p->arg, white);
			c += 1;
		}
		c += 4;
		s.a++;
	}
	c += 1;
	return (true);
}

// 07AA: each piece's value (data ROM $1B6 by type) in word $63F + square
void PieceValues (void)
{
	c += 1;
	Fill(0x63f, 0x83, 0);
	c += 1;
	for (s.a = 0x15; s.a != 0x6e; )
	{
		c += 4;
		const uint16	piece = RdW(s.a);
		if (piece && !(c += 1, piece & 0x8000))
		{
			s.tr = 0x1b6;
			c += 10; WrW(0x63f + s.a, Rom(0x1b6 + ((piece & 0x1e) >> 1)));
		}
		c += 4;
		s.a++;
	}
	c += 1;
}

// 07C5: each side's pieces as a list, most valuable first: heads in words $745 (black) and $746 (white), each
// square's next in $745 + square
void ValueLists (void)
{
	c += 1;
	c += 2; WrW(0x745, 0);
	c += 2; WrW(0x746, 0);
	c += 1;
	for (s.trb = 0x15; s.trb != 0x6e; )
	{
		c += 4;
		const uint16	piece = RdW(s.trb);
		if (piece && !(c += 1, piece & 0x8000))
		{
			c += 4;
			s.k = (piece & 0x40) ? 0 : 1;
			if (s.k)
				c += 1;
			const uint16	v = RdW(0x63f + s.trb);
			for (;;)
			{
				c += 14;
				s.l = s.k;
				s.k = RdW(0x745 + s.l);
				if (v >= RdW(0x63f + s.k))
					break;
			}
			c += 4; WrW(0x745 + s.trb, s.k);
			c += 4; WrW(0x745 + s.l, s.trb);
		}
		c += 6;
		s.trb++;
	}
	c += 1;
}

// ---- 07F1 (black) and 0A6B (white): each side's pieces, most valuable first, mark the squares they cover: the
// side's map ($1A4 black, $227 white, both from $7878) shifts its low byte up and takes the piece's value (so it ends
// with the two cheapest attackers), and the count map $539 adds 1 (black) or $100 (white). A pinned piece counts
// the squares off its line only where the pinner's own attacks reach (the other side's map $433 / $4B6 ANDs L).
// Ranging pieces x-ray on through pieces of theirs that move the same way (data ROM $216-$276), those squares
// counting only.

enum { S_CALLMARK = 1, S_COND, S_MARK, S_COUNT, S_XRAY };
struct SOp { uint8 op; int8 off; uint16 tab; };
const SOp	kSupToWait[] = { { 0, 0, 0 } };


const SOp	*kSupport[2][80];	// data ROM $1C6 (black) and $29B (white): pin mark / 2 + type, read from the dump

// the square A + off: its two cheapest attackers and its count (14 words; the count's write closes them)
inline void SupMark (int off, bool white)
{
	const uint32	m = (uint32) ((white ? 0x227 : 0x1a4) + s.a + off), n = (uint32) (0x539 + s.a + off);
	c += 8; WrW(m, (uint16) (((RdW(m) & 0xff) << 8) | s.k));
	c += 6; WrW(n, (uint16) (RdW(n) + (white ? 0x100 : 1)));
}

// the count alone (6 words)
inline void SupCount (int off, bool white)
{
	const uint32	n = (uint32) (0x539 + s.a + off);
	c += 6; WrW(n, (uint16) (RdW(n) + (white ? 0x100 : 1)));
}

// 0821 / 0A95: an x-ray along DR (the table that lets it through pieces in TR); A back from TRB at the end
void SupRay (bool white)
{
	do
	{
		c += 1;
		s.a = (uint16) (s.a + FromDR());
		SupMark(0, white);
		c += 4;
	} while (!RdW(s.a));
	c += 1;
	if (!(RdW(s.a) & 0x8000))
	{
		c += 1;
		for (;;)
		{
			// the piece reached: the table says on through it (2), one square past it (1), or stop (0)
			c += 8;
			const uint16	v = (uint16) (Rom((uint32) (s.tr + ((RdW(s.a) & 0x3e) >> 1))) - 1);
			s.b = v;
			if (v & 0x8000)
				break;
			c += 1;
			if (!v)
			{
				c += 1;
				s.a = (uint16) (s.a + FromDR());
				SupCount(0, white);
				break;
			}
			do
			{
				c += 1;
				s.a = (uint16) (s.a + FromDR());
				SupCount(0, white);
				c += 4;
			} while (!RdW(s.a));
			c += 1;
			if (RdW(s.a) & 0x8000)
				break;
		}
	}
	c += 1;
	s.a = s.trb;
}

// FALSE: the chip went back to its command wait
bool Support (bool white)
{
	c += 1;
	Fill(white ? 0x227 : 0x1a4, 0x83, 0x7878);
	if (!white)
		Fill(0x539, 0x83, 0);
	c += 2;
	s.a = RdW(white ? 0x746 : 0x745);
	do
	{
		c += 28;
		s.k = RdW(0x63f + s.a);
		const uint16	pin = RdW(0x9e + s.a);
		s.l = Rom((uint32) ((white ? 0x2eb : 0x296) + (uint16) ((int16) pin >> 5)));
		s.trb = s.a;
		const uint32	idx = (uint32) (((RdW(s.a) & 0x1e) | pin) >> 1);
		s.tr = white ? 0x29b : 0x1c6;
		const SOp		*p = idx < 80 ? kSupport[white][idx] : kSupToWait;
		if (idx >= 80)
			s.unknown = 1;
		if (p == kSupToWait)
			return (false);
		if (p)
		{
			for (; p->op; p++)
				switch (p->op)
				{
					case S_CALLMARK:
						c += 1;
						SupMark(p->off, white);
						break;
					case S_COND:
					{
						const uint32	w = (uint32) ((white ? 0x4b6 : 0x433) + s.a + p->off);
						c += 1 + 6;
						if (RdW(w) & s.l)
							SupCount(p->off, white);
						else
							c += 1;
						break;
					}
					case S_MARK:
						SupMark(p->off, white);
						break;
					case S_COUNT:
						SupCount(p->off, white);
						break;
					case S_XRAY:
						c += 1; ToDR((uint16) (int16) p->off);
						s.tr = p->tab;
						c += 2;
						SupRay(white);
						break;
				}
			c += 1;
		}
		c += 5;
		s.a = RdW(0x745 + s.a);
	} while (s.a);
	c += 1;
	return (true);
}

// ---- 0CDF: each square's exchange: black's and white's cheapest attackers (K, L) and their second ones ($7D2,
// $7D3), against the attack counts (doubled, plus one for the side whose piece stands there). The side with more
// keeps its cheapest less the other's second (when the other has 2 or more); level, both, kept only from 3 up.
// Word $3B0 + square = L << 8 | K. DR carries the counts on the way.

// a count doubled, plus one when the piece on the square has `bit` (the colour bits come out of SHL1's carry)
inline uint16 Weighted (uint16 count, uint16 piece, int bit) { return ((uint16) ((count << 1) | ((piece >> bit) & 1))); }

inline uint16 Swap (uint16 v) { return ((uint16) ((v << 8) | (v >> 8))); }

void Exchange (void)
{
	c += 1 + 1;
	for (s.a = 0x15; s.a != 0x6e; )
	{
		c += 4;
		if (!(RdW(s.a) & 0x8000))
		{
			s.trb = s.a;
			const uint16	bm = RdW(0x1a4 + s.a);
			s.k = bm & 0xff;
			c += 10; WrW(0x7d2, (uint16) (bm >> 8));
			const uint16	wm = RdW(0x227 + s.a);
			s.l = wm & 0xff;
			c += 9; WrW(0x7d3, (uint16) (wm >> 8));
			const uint16	cnt = RdW(0x539 + s.a);
			c += 6; ToDR(cnt & 0xff);
			s.tr = (uint16) (cnt >> 8);
			const uint16	piece = RdW(s.a);
			c += 7; FromDR();
			const uint16	bw = Weighted(cnt & 0xff, Swap(piece), 14), ww = Weighted(s.tr, Swap(piece), 13);
			c += 2; ToDR(bw);
			s.tr = ww;
			c += 4; FromDR();
			c += 2;
			if (bw < ww)
			{
				c += 2; FromDR();
				c += 1;
				if (bw < 3)
				{
					c += 2;
					s.l = 0;
				}
				else
				{
					c += 5;
					const uint16	two = RdW(0x7d2);
					if (s.l < two) { c += 2; s.l = 0; }
					else s.l = (uint16) (s.l - two);
				}
			}
			else if (bw == ww)
			{
				c += 1;
				c += 5;
				const uint16	w2 = RdW(0x7d3), b2 = RdW(0x7d2);
				if (s.k < w2) { c += 1; s.k = 0; } else s.k = (uint16) (s.k - w2);
				c += 5;
				if (s.l < b2) { c += 1; s.l = 0; } else s.l = (uint16) (s.l - b2);
				c += 3;
				if (s.k < 3) { c += 2; s.k = 0; s.l = 0; }
			}
			else
			{
				c += 1 + 3;
				if (ww < 3)
				{
					c += 2;
					s.k = 0;
				}
				else
				{
					c += 5;
					const uint16	two = RdW(0x7d3);
					if (s.k < two) { c += 2; s.k = 0; }
					else s.k = (uint16) (s.k - two);
				}
			}
			c += 8; WrW(0x3b0 + s.a, (uint16) (Swap(s.l) | s.k));
		}
		c += 4;
		s.a++;
	}
	c += 1;
}

// ---- 0D3F (black) and 0F19 (white): each piece, from the most valuable, sums the king-ring values ($6C2) of the
// squares it reaches, plus 2 for each target whose exchange there doesn't lose it the piece (the other side's part
// of $3B0, plus the target's value, not under its own); a pinned piece only counts the ring values off its line.
// Word $2AA + square gets the sum.

enum { M_STEP = 1, M_STEPR, M_RAY, M_RAYR };
struct MOp { int8 op; int8 off; };
const MOp	kMobToWait[] = { { 0, 0 } };

const MOp	*kMobBTable[80];	// data ROM $2F0, read from the dump
const MOp	*kMobWTable[80];	// data ROM $340, read from the dump

// the target A: worth taking (2) when the exchange there doesn't lose the piece (value L)
inline void MobGain (bool white)
{
	c += 4;
	s.tr = RdW(0x63f + s.a);
	const uint16	x = RdW(0x3b0 + s.a);
	c += white ? 8 : 9;
	const uint16	sum = (uint16) ((white ? (x & 0xff) : (x >> 8)) + s.tr);
	if (sum < s.l)
		return;
	c += 3;
	s.k = (uint16) (s.k + 2);
}

void MobStep (int off, bool full, bool white)
{
	c += 2 + 5;
	s.a = (uint16) (s.a + off);
	const uint16	v = RdW(s.a);
	if (!(v & 0x8000))
	{
		c += 6;
		s.k = (uint16) (s.k + RdW(0x6c2 + s.a));
		if (full)
		{
			c += 4;
			if (!(v & (white ? 0x20 : 0x40)))
				MobGain(white);
		}
	}
	c += 1;
	s.a = s.trb;
}

void MobRay (int dir, bool full, bool white)
{
	c += 1; ToDR((uint16) dir);
	c += 1 + 1;
	for (;;)
	{
		c += 1;
		s.a = (uint16) (s.a + FromDR());
		c += 4;
		if (RdW(s.a))
			break;
		c += 6;
		s.k = (uint16) (s.k + RdW(0x6c2 + s.a));
		if (full)
		{
			c += 4;
			s.tr = RdW(0x63f + s.a);
			const uint16	x = RdW(0x3b0 + s.a);
			c += white ? 8 : 9;
			if ((uint16) ((white ? (x & 0xff) : (x >> 8)) + s.tr) >= s.l)
			{
				c += 3;
				s.k = (uint16) (s.k + 2);
			}
		}
	}
	c += 1;
	const uint16	v = RdW(s.a);
	if (!(v & 0x8000))
	{
		c += 6;
		s.k = (uint16) (s.k + RdW(0x6c2 + s.a));
		if (full)
		{
			c += 4;
			if (!(v & (white ? 0x20 : 0x40)))
				MobGain(white);
		}
	}
	c += 1;
	s.a = s.trb;
}

// FALSE: the chip went back to its command wait
bool Mobility (bool white)
{
	c += 1;
	if (!white)
		Fill(0x2aa, 0x83, 0);
	c += 2;
	s.a = RdW(white ? 0x746 : 0x745);
	do
	{
		c += 23;
		s.trb = s.a;
		s.k = RdW(0x2aa + s.a);
		s.l = RdW(0x63f + s.a);
		const uint32	idx = (uint32) (((RdW(s.a) & 0x1e) | RdW(0x9e + s.a)) >> 1);
		s.tr = white ? 0x340 : 0x2f0;
		const MOp		*p = idx < 80 ? (white ? kMobWTable : kMobBTable)[idx] : kMobToWait;
		if (idx >= 80)
			s.unknown = 1;
		if (p == kMobToWait)
			return (false);
		if (p)
		{
			for (; p->op; p++)
				switch (p->op)
				{
					case M_STEP:	MobStep(p->off, true, white); break;
					case M_STEPR:	MobStep(p->off, false, white); break;
					case M_RAY:		MobRay(p->off, true, white); break;
					case M_RAYR:	MobRay(p->off, false, white); break;
				}
			c += 1;
		}
		c += 4; WrW(0x2aa + s.a, s.k);
		c += 5;
		s.a = RdW(0x745 + s.a);
	} while (s.a);
	c += 1;
	return (true);
}

// ---- 10EA: material. The hands by the data ROM's tables (black's added, white's taken off, each side's worth of
// one more such piece in $7D7 / $7DF), times 8; then each piece on the board is priced by its mobility (data ROM $390
// by $2AA, times 5 / 2 for the types $4B0 marks) and type ($490), counted into the total, and its capture value
// (an eighth of that plus $4A0, plus what the taker's hand gains) goes into $63F + square. Word $97 = the total.
void Material (void)
{
	static const uint16	kHand[7] = { 0x4c0, 0x4d4, 0x4da, 0x4e0, 0x4e6, 0x4ec, 0x4f0 };
	c += 1 + 1;
	s.k = 0;
	for (int i = 0; i < 7; i++)
		for (int white = 0; white < 2; white++)
		{
			const uint32	at = (uint32) (kHand[i] + RdW((white ? 0x8b : 0x83) + i));
			s.k = (uint16) (white ? s.k - Rom(at) : s.k + Rom(at));
			s.b = (uint16) (Rom(at + 1) - Rom(at));
			s.a = (uint16) at;
			c += 14; WrW((white ? 0x7df : 0x7d7) + i, s.b);
		}
	c += 5;
	s.k = (uint16) (s.k << 3);
	c += 2; WrW(0x7de, 0);
	c += 2; WrW(0x7e6, 0);
	c += 1;
	for (s.trb = 0x15; s.trb != 0x6e; )
	{
		c += 4;
		const uint16	piece = RdW(s.trb);
		if (piece && !(c += 1, piece & 0x8000))
		{
			c += 9;
			const uint16	type = (piece & 0x1e) >> 1;
			s.tr = type;
			const uint16	x = Rom((uint32) (0x390 + RdW(0x2aa + s.trb)));
			if (!Rom(0x4b0 + type))
			{
				c += 8;
				s.a = x;
			}
			else
			{
				c += 11;
				const uint16	five = (uint16) (x * 5);
				s.a = (uint16) ((five >> 1) | (five & 0x8000));
			}
			c += 12;
			s.a = (uint16) (s.a + Rom(0x490 + type));
			s.l = s.a;
			s.a = (uint16) ((int16) s.a >> 3);
			s.a = (uint16) (s.a + Rom(0x4a0 + type));
			c += 8;
			s.tr = (uint16) ((type & 0xe) >> 1);
			const bool	white = (piece & 0x20) != 0;
			c += 4;
			s.a = (uint16) (s.a + RdW((white ? 0x7d7 : 0x7df) + s.tr));
			c += 4; WrW(0x63f + s.trb, s.a);
			if (!white)
			{
				c += 4;
				s.k = (uint16) (s.k + s.l);
			}
			else
			{
				c += 3;
				s.k = (uint16) (s.k - s.l);
			}
		}
		c += 6;
		s.trb++;
	}
	s.tr = 0x6e;
	c += 2; WrW(0x97, s.k);
	c += 1;
}

// ---- 120E: the exchange again, after the second support pass: as 0CDF for $3B0, and $433 + square gets what each
// side nets (its cheapest less the other's, never below 0; white's << 8), DR carrying black's
void Exchange2 (void)
{
	LAB_ENTER(0x120e);
	c += 1 + 1;
	for (s.trb = 0x15; s.trb != 0x6e; )
	{
		c += 4;
		if (!(RdW(s.trb) & 0x8000))
		{
			const uint16	bm = RdW(0x1a4 + s.trb);
			s.k = bm & 0xff;
			c += 9; ToDR(s.k);
			c += 2; WrW(0x7d2, (uint16) (bm >> 8));
			const uint16	wm = RdW(0x227 + s.trb);
			s.l = wm & 0xff;
			s.tr = s.l;
			c += 11; WrW(0x7d3, (uint16) (wm >> 8));
			const uint16	cnt = RdW(0x539 + s.trb);
			c += 9; WrW(0x7d4, cnt & 0xff);
			c += 2; WrW(0x7d5, (uint16) (cnt >> 8));
			const uint16	piece = Swap(RdW(s.trb));
			const uint16	bw = Weighted(cnt & 0xff, piece, 14), ww = Weighted(cnt >> 8, piece, 13);
			c += 8; WrW(0x7d4, bw);
			c += 4; WrW(0x7d5, ww);
			c += 4;
			if (bw < ww)
			{
				c += 4;
				if (bw < 3)
				{
					c += 1;
					s.l = 0;
				}
				else
				{
					c += 5;
					const uint16	two = RdW(0x7d2);
					if (s.l < two) { c += 1; s.l = 0; }
					else s.l = (uint16) (s.l - two);
				}
				c += 2; FromDR();
				const uint16	d = cdr;
				c += 2;
				if (s.tr < d) { c += 2; s.tr = 0; }
				else s.tr = (uint16) (s.tr - d);
			}
			else if (bw == ww)
			{
				c += 1 + 5;
				const uint16	w2 = RdW(0x7d3), b2 = RdW(0x7d2);
				if (s.k < w2) { c += 1; s.k = 0; } else s.k = (uint16) (s.k - w2);
				c += 5;
				if (s.l < b2) { c += 1; s.l = 0; } else s.l = (uint16) (s.l - b2);
				c += 3;
				if (s.k < 3) { c += 2; s.k = 0; s.l = 0; }
				c += 1; FromDR();
				const uint16	d = cdr;
				c += 2;
				if (d < s.l) { ToDR((uint16) (d - s.l)); c += 1; c += 1; ToDR(0); }
				else { ToDR((uint16) (d - s.l)); c += 1; }
				c += 4;
				if (s.tr < s.k) { c += 1; s.tr = 0; }
				else s.tr = (uint16) (s.tr - s.k);
			}
			else
			{
				c += 1 + 4;
				if (ww < 3)
				{
					c += 1;
					s.k = 0;
				}
				else
				{
					c += 5;
					const uint16	two = RdW(0x7d3);
					if (s.k < two) { c += 1; s.k = 0; }
					else s.k = (uint16) (s.k - two);
				}
				c += 1; FromDR();
				const uint16	d = cdr;
				c += 2;
				if (d < s.tr) { ToDR((uint16) (d - s.tr)); c += 2; ToDR(0); c += 1; }
				else { ToDR((uint16) (d - s.tr)); c += 1; }
			}
			c += 7; WrW(0x3b0 + s.trb, (uint16) (s.k | Swap(s.l)));
			c += 3; FromDR();
			c += 4; WrW(0x433 + s.trb, (uint16) (Swap(s.tr) | cdr));
		}
		c += 6;
		s.trb++;
	}
	c += 1;
}

// ---- 2000 (black) and 2692 (white): threats. Each piece of the side (not pinned), from the most valuable, tries its
// moves to squares where the exchange doesn't lose it (its value K under the other side's part of $3B0), and marks
// what it would newly attack from there: $5BC + square gets a flag (black 1, white | $100), the board map $2AA the
// mover's value (black's low byte, white's high). Rays mark on while the target's net ($433, the other side's part)
// stays above K. Then the drops from the hand do the same into the drop map $32D. The horse and dragon keep the 8
// flags round themselves and put them back after.

enum { T_MK = 1, T_SF, T_RY, T_TF, T_IO };
struct TOp { int8 op; int8 off; int8 arg; };
enum { H_STEP = 1, H_KSTEP, H_BRAY, H_LANCE, H_SAVE, H_RESTORE };
struct HOp { int8 op; int8 off; const TOp *empty, *capture; };
const HOp	kHndToWait[] = { { 0, 0, NULL, NULL } };

const HOp	*kHndB[16];		// data ROM $4F4, read from the dump
const HOp	*kHndW[16];		// data ROM $504, read from the dump

// the flag at `sq`: black writes 1 (4 words), white ORs in $100 (6)
inline void ThrFlag (uint32 sq, bool white)
{
	if (white) { c += 6; WrW(0x5bc + sq, RdW(0x5bc + sq) | 0x100); }
	else { c += 4; WrW(0x5bc + sq, 1); }
}

// the flag and the mover's value in `map` at `sq` (black 11 words, white 15)
inline void ThrMark (uint32 sq, uint32 map, bool white)
{
	ThrFlag(sq, white);
	const uint16	v = RdW(map + sq);
	if (white) { c += 9; WrW(map + sq, Swap((uint16) (Swap(v & 0xff) | s.k))); }
	else { c += 7; WrW(map + sq, (uint16) ((v & 0xff00) | s.k)); }
}

// 217E / 219A / 281E / 283D: a ray from A along DR, marking each square while the other side's net there ($433)
// stays above K, through empty squares; A back from L at the end
void ThrRay (uint32 map, bool white)
{
	s.l = s.a;
	c += 1;
	for (;;)
	{
		c += 1;
		s.a = (uint16) (s.a + FromDR());
		ThrMark(s.a, map, white);
		const uint16	net = RdW(0x433 + s.a);
		s.tr = white ? (uint16) (net & 0xff) : (uint16) (net >> 8);
		c += white ? 9 : 10;
		if (s.k >= s.tr)
			break;
		c += 4;
		if (RdW(s.a) & 0xe0)
			break;
	}
	c += 1;
	s.a = s.l;
}

// a "new attacks" routine, from A (the square moved to), to its RT
void ThrNew (const TOp *p, bool white)
{
	for (; p->op; p++)
		switch (p->op)
		{
			case T_MK:
				c += 1;
				ThrMark((uint32) (s.a + p->off), 0x2aa, white);
				break;
			case T_SF:
				c += 1;
				ThrMark(s.trb, 0x2aa, white);
				break;
			case T_RY:
				c += 1; ToDR((uint16) (int16) p->off);
				c += 1;
				ThrRay(0x2aa, white);
				break;
			case T_TF:
				ThrFlag((uint32) (s.a + p->off), white);
				break;
			case T_IO:
				c += 5;
				if (RdW(s.trb + p->off))
				{
					c += 1;
					ThrMark((uint32) (s.a + p->arg), 0x2aa, white);
				}
				break;
		}
	c += 1;
}

// 20F1 / 276A with its HCALL: TR = the other side's part of the exchange at A; does the mover (K) stay under it?
inline bool ThrSafe (bool white)
{
	const uint16	x = RdW(0x3b0 + s.a);
	s.tr = white ? (uint16) (x & 0xff) : (uint16) (x >> 8);
	c += 1 + (white ? 8 : 9);
	return (s.k < s.tr);
}

void ThrPiece (const HOp *p, bool white)
{
	const uint16	own = white ? 0xa0 : 0xc0, enemy = white ? 0x40 : 0x20;
	for (; p->op; p++)
		switch (p->op)
		{
			case H_STEP:
			case H_KSTEP:
			{
				c += 3 + 5;
				s.a = (uint16) (s.trb + p->off);
				if (RdW(s.a) & own) { c += 1; break; }
				if (p->op == H_KSTEP)
				{
					c += 6;
					if (RdW(0x121 + s.a) & (white ? 0x0080 : 0x8000)) { c += 1; break; }
				}
				else
				{
					const bool	safe = ThrSafe(white);
					c += 1;
					if (!safe) { c += 1; break; }
				}
				c += 1;
				ThrNew(p->empty, white);
				break;
			}
			case H_BRAY:
			case H_LANCE:
			{
				c += p->op == H_BRAY ? 2 : 1;
				s.a = s.trb;
				for (;;)
				{
					s.tr = (uint16) (int16) p->off;
					c += 6;
					s.a = (uint16) (s.a + p->off);
					if (RdW(s.a) & 0xe0)
						break;
					if (p->op == H_LANCE)
						continue;
					const bool	safe = ThrSafe(white);
					c += 1;
					if (safe)
					{
						c += 1;
						ThrNew(p->empty, white);
					}
				}
				c += 3;
				if (RdW(s.a) & enemy)
				{
					const bool	safe = ThrSafe(white);
					c += 1;
					if (safe)
					{
						c += 1;
						ThrNew(p->capture, white);
					}
				}
				break;
			}
			case H_SAVE:
			case H_RESTORE:
			{
				static const int8	kRound[8] = { -11, -10, -9, -1, 1, 9, 10, 11 };
				c += 1;
				for (int i = 0; i < 8; i++)
				{
					const int	off = white ? -kRound[i] : kRound[i];
					c += 6;
					if (p->op == H_SAVE)
						WrW(0x7cf + i, RdW(0x5bc + s.trb + off));
					else
						WrW(0x5bc + s.trb + off, RdW(0x7cf + i));
				}
				s.a = 0x7d7;
				break;
			}
		}
	c += 1;
}

// the drops: each hand piece onto each empty square where the other side's net doesn't beat its value
struct TDrop { uint16 hand, value, first, end; const TOp *ops; };
TDrop		kThrDrops[2][7];	// read from the dump

// a drop routine (inline marks into the drop map, or rays), to its RT
void ThrDrop (const TOp *p, bool white)
{
	for (; p->op; p++)
		if (p->op == T_MK)
			ThrMark((uint32) (s.a + p->off), 0x32d, white);
		else
		{
			c += 1; ToDR((uint16) (int16) p->off);
			c += 1;
			ThrRay(0x32d, white);
		}
	c += 1;
}

// FALSE: the chip went back to its command wait
bool Threats (bool white)
{
	c += 1;
	if (!white)
	{
		Fill(0x2aa, 0x83, 0x7878);
		Fill(0x32d, 0x83, 0x7878);
		Fill(0x5bc, 0x83, 0);
	}
	c += 2;
	s.trb = RdW(white ? 0x746 : 0x745);
	do
	{
		c += 5;
		if (!RdW(0x9e + s.trb))
		{
			c += 4;
			s.k = RdW(0x63f + s.trb);
			c += 9;
			const HOp	*p = (white ? kHndW : kHndB)[(RdW(s.trb) & 0x1e) >> 1];
			s.tr = white ? 0x504 : 0x4f4;
			if (p == kHndToWait)
				return (false);
			ThrPiece(p, white);
		}
		c += 5;
		s.trb = RdW(0x745 + s.trb);
	} while (s.trb);

	for (int i = 0; i < 7; i++)
	{
		const TDrop	&dr = kThrDrops[white][i];
		c += 4;
		if (!RdW(dr.hand))
			continue;
		c += 2;
		s.k = dr.value;
		for (s.trb = dr.first; s.trb != dr.end; )
		{
			c += 4;
			if (!RdW(s.trb))
			{
				bool	go = true;
				if (dr.hand == (white ? 0x8b : 0x83))
				{
					c += 8;
					go = !RdW((white ? 0x7c6 : 0x7bd) + Rom(0xec + s.trb));
				}
				if (go)
				{
					const uint16	net = RdW(0x433 + s.trb);
					c += white ? 8 : 9;
					if (dr.value < (white ? (uint16) (net & 0xff) : (uint16) (net >> 8)))
					{
						c += 2;
						s.a = s.trb;
						ThrDrop(dr.ops, white);
					}
				}
			}
			c += 6;
			s.trb++;
		}
		s.tr = dr.end;
	}
	c += 1;
	return (true);
}

// ---- 2DC4: after the threats, each square's two cheapest black pieces that reach it (attacking, or threatening to
// by a move or a drop: $7D0, $7D2) and white's ($7D1, $7D3); the attack counts plus the threat flags into $5BC; and
// the exchange as 0CDF had it from those, now in $4B6 + square (white's part << 8)
void Exchange3 (void)
{
	LAB_ENTER(0x2dc4);
	c += 1 + 1;
	for (s.trb = 0x15; s.trb != 0x6e; )
	{
		c += 4;
		if (!(RdW(s.trb) & 0x8000))
		{
			for (int white = 0; white < 2; white++)
			{
				const uint16	t = RdW(0x2aa + s.trb), d = RdW(0x32d + s.trb), at = RdW((white ? 0x227 : 0x1a4) + s.trb);
				const uint16	a = white ? (uint16) (t >> 8) : (uint16) (t & 0xff), b = white ? (uint16) (d >> 8) : (uint16) (d & 0xff);
				c += white ? 15 : 13;
				s.k = a;
				if (!(a < b)) { c += 1; s.k = b; }
				c += 7;
				const uint16	c1 = at & 0xff, c2 = (uint16) (at >> 8);
				if (s.k < c1)
				{
					c += 3;
					s.l = s.k;
					s.k = c1;
				}
				else
				{
					c += 6;
					s.l = c1;
					if (!(s.k < c2)) { c += 1; s.k = c2; }
				}
				c += 2; WrW(white ? 0x7d1 : 0x7d0, s.l);
				c += 2; WrW(white ? 0x7d3 : 0x7d2, s.k);
			}
			const uint16	sum = (uint16) (RdW(0x539 + s.trb) + RdW(0x5bc + s.trb));
			c += 9; WrW(0x5bc + s.trb, sum);
			const uint16	bt = sum & 0xff, wt = (uint16) (sum >> 8);
			c += 4; ToDR(bt);
			s.tr = wt;
			const uint16	piece = Swap(RdW(s.trb));
			const uint16	bw = Weighted(bt, piece, 14), ww = Weighted(wt, piece, 13);
			c += 1 + 4;
			c += 1; FromDR();
			c += 2; ToDR(bw);
			s.tr = ww;
			c += 3;
			c += 1; FromDR();
			c += 2;
			const uint16	bmin = RdW(0x7d0), wmin = RdW(0x7d1), bsec = RdW(0x7d2), wsec = RdW(0x7d3);
			if (bw < ww)
			{
				c += 2; FromDR();
				c += 1;
				uint16	v;
				if (bw < 3) { c += 1; v = 0; }
				else
				{
					c += 5;
					if (wmin < bsec) { c += 1; v = 0; } else v = (uint16) (wmin - bsec);
				}
				c += 7; WrW(0x4b6 + s.trb, (uint16) (Swap(v) | bmin));
				c += 1;
			}
			else if (bw == ww)
			{
				c += 1;
				c += 2; FromDR();
				c += 1;
				if (bw < 3)
				{
					c += 4; WrW(0x4b6 + s.trb, 0);
					c += 1;
				}
				else
				{
					uint16	v, u;
					c += 5;
					if (bmin < wsec) { c += 1; v = 0; } else v = (uint16) (bmin - wsec);
					c += 5;
					if (wmin < bsec) { c += 1; u = 0; } else u = (uint16) (wmin - bsec);
					c += 6; WrW(0x4b6 + s.trb, (uint16) (v | Swap(u)));
				}
			}
			else
			{
				c += 1 + 3;
				uint16	v;
				if (ww < 3) { c += 1; v = 0; }
				else
				{
					c += 5;
					if (bmin < wsec) { c += 1; v = 0; } else v = (uint16) (bmin - wsec);
				}
				c += 8; WrW(0x4b6 + s.trb, (uint16) (v | Swap(wmin)));
				c += 1;
			}
		}
		c += 6;
		s.trb++;
	}
	c += 1;
}

// ---- 2E71: control. For each square, its ring weight ($7D0 = the ring value << 4, low nibble cleared) against
// each exchange map ($3B0, $433, $4B6): where black's and white's parts differ, a term from the data ROM's curve
// ($514) and the multiplier goes twice into word $98, added when white's side is the stronger, taken off when
// black's.

inline uint16 Shr1 (uint16 v) { return ((uint16) ((v >> 1) | (v & 0x8000))); }
inline void MulMN (uint16 k, uint16 l, uint16 &m, uint16 &n)
{
	const int32	p = (int32) (int16) k * (int16) l;
	m = (uint16) (p >> 15);
	n = (uint16) (p << 1);
}

// 2EFE / 2F03: A into word $98, added (with the HJMP on) or taken off; doubled first for the $3B0 map
inline void ControlAdd (bool twice)
{
	if (twice) s.a = (uint16) (s.a << 1);
	c += twice ? 4 : 3; WrW(0x98, (uint16) (RdW(0x98) + s.a));
	c += 1;
}
inline void ControlSub (bool twice)
{
	if (twice) s.a = (uint16) (s.a << 1);
	c += twice ? 5 : 4; WrW(0x98, (uint16) (RdW(0x98) - s.a));
}

// one side zero: the other's curve value times the ring weight, its middle byte
inline void ControlOne (uint16 part)
{
	s.k = Rom(0x514 + part);
	s.l = RdW(0x7d0);
	uint16	m, n;
	MulMN(s.k, s.l, m, n);
	s.tr = 0xff;
	s.a = (uint16) (Shr1(Swap((uint16) (n | m))) & 0xff);
	c += 14;
}

void ControlTerm (uint32 map, bool twice)
{
	const uint16	x = RdW(map + s.trb);
	const uint16	bk = x & 0xff, wt = (uint16) (x >> 8);
	s.k = bk;
	c += 9;
	if (bk == wt)
		return;
	s.tr = 0x5a;
	c += 4;
	if (bk >= 0x5a)
	{
		c += 3;
		if (wt >= 0x5a)
			return;
		c += 3;
		s.a = RdW(0x7d0);
		ControlSub(twice);
		return;
	}
	c += 3;
	if (wt >= 0x5a)
	{
		c += 2;
		s.a = RdW(0x7d0);
		ControlAdd(twice);
		return;
	}
	c += 3;
	if (!bk)
	{
		ControlOne(wt);
		ControlAdd(twice);
		return;
	}
	c += 2;
	if (!wt)
	{
		ControlOne(bk);
		ControlSub(twice);
		return;
	}

	// both sides: the curve values' product picks a second curve value, the difference times the ring weight
	// scales it
	const uint16	k1 = Rom(0x514 + bk), l1 = Rom(0x514 + wt);
	s.k = k1;
	c += 6; WrW(0x7d1, k1);
	s.l = l1;
	c += 5; WrW(0x7d2, l1);
	uint16	m, n;
	MulMN(k1, l1, m, n);
	uint16	a = (uint16) (0 - n);
	const uint16	b = (uint16) (2 - m - (n != 0));
	a = (uint16) ((a & 0xfe00) | b);
	s.tr = Shr1(Swap(a));
	c += 10;
	c += 5;
	const bool	neg = k1 < l1;
	if (neg)
		c += 2;
	s.k = neg ? (uint16) (l1 - k1) : (uint16) (k1 - l1);
	s.l = RdW(0x7d0);
	MulMN(s.k, s.l, m, n);
	s.k = (uint16) ((Shr1(n) & 0x7fff) | Swap(Shr1(Swap((uint16) (m & 1)))));		// the product's low word
	s.l = Rom(s.tr);
	MulMN(s.k, s.l, m, n);
	s.a = m;
	c += 21;
	if (neg)
		ControlAdd(twice);
	else
		ControlSub(twice);
}

void Control (void)
{
	LAB_ENTER(0x2e71);
	c += 1 + 1;
	for (s.trb = 0x15; s.trb != 0x6e; )
	{
		c += 4;
		if (!(RdW(s.trb) & 0x8000))
		{
			const uint16	ring = RdW(0x6c2 + s.trb);
			s.tr = 0xf0;
			c += 9; WrW(0x7d0, (uint16) (((ring << 4) | 15) & 0xf0));
			ControlTerm(0x3b0, true);
			ControlTerm(0x433, false);
			ControlTerm(0x4b6, false);
		}
		c += 6;
		s.trb++;
	}
	s.tr = 0x6e;
	c += 1;
}

// ---- 301D: white's best captures. Each white piece's captures (and moves into or within the zone, with a promotion
// bonus per piece, $7CF) get a gain from the exchange maps; the best five go into a sorted list of 5-word records at
// $6C3 (gain, $7D5, from, to, $7D4: the line the ray crossed under black's attack), the best gain's bound into $6C2.
// Then a third record that shares squares with the first two gives way to the fourth or fifth, and the first three
// records' lines are marked in $1A4 (1, 2, 4).

enum { C_CAP = 1, C_PROMO, C_RCAP, C_RPROMO, C_KCAP };
struct COp { int8 op; int8 off; uint8 bonus; };
const COp	kCapToWait[] = { { 0, 0, 0 } };

const COp	*kCapTable[80];	// data ROM $56E, read from the dump

// a record's 5 words copied one place down (4 words each)
inline void CapShift (uint32 from, uint32 to)
{
	for (uint32 i = 0; i < 5; i++)
	{
		c += 4;
		WrW(to + i, RdW(from + i));
	}
}

// the new record at `at`: from TRB, to A, gain L, then $7D4 and $7D5, and the RT
inline void CapRecord (uint32 at)
{
	c += 2; WrW(at + 2, s.trb);
	c += 2; WrW(at + 3, s.a);
	c += 2; WrW(at, s.l);
	c += 4; WrW(at + 4, RdW(0x7d4));
	c += 4; WrW(at + 1, RdW(0x7d5));
	c += 1;
}

// 3130: the gain L into the list, if it beats the fifth
void CapInsert (void)
{
	c += 4;
	if (!(RdW(0x6d7) < s.l)) { c += 1; return; }
	c += 4;
	if (!(RdW(0x6d2) < s.l)) { CapRecord(0x6d7); return; }
	c += 4;
	if (!(RdW(0x6cd) < s.l)) { CapShift(0x6d2, 0x6d7); CapRecord(0x6d2); return; }
	c += 4;
	if (!(RdW(0x6c8) < s.l)) { CapShift(0x6d2, 0x6d7); CapShift(0x6cd, 0x6d2); CapRecord(0x6cd); return; }
	c += 4;
	if (!(RdW(0x6c3) < s.l)) { CapShift(0x6d2, 0x6d7); CapShift(0x6cd, 0x6d2); CapShift(0x6c8, 0x6cd); CapRecord(0x6c8); return; }
	// a new best: its bound ($7D3) kept when not negative and there's no line, else 0, in $6C2
	c += 4;
	if (!(RdW(0x7d3) & 0x8000))
	{
		c += 4;
		if (!RdW(0x7d4))
			goto keep;
	}
	c += 2; WrW(0x7d3, 0);
keep:
	c += 4; WrW(0x6c2, RdW(0x7d3));
	CapShift(0x6d2, 0x6d7); CapShift(0x6cd, 0x6d2); CapShift(0x6c8, 0x6cd); CapShift(0x6c3, 0x6c8);
	CapRecord(0x6c3);
}

// 30F6: the gain of the capture TRB x A (L = the target's value, K = the taker's), with DR's bonus on both
void CapGain (void)
{
	c += 2; WrW(0x7d3, s.l);
	c += 3;
	if (s.l >= 0x78)
	{
		CapInsert();
		return;
	}
	c += 2; s.k = (uint16) (s.k + FromDR());
	c += 1;
	c += 2; s.l = (uint16) (s.l + FromDR());
	c += 1;
	c += 3;
	const uint16	bonus = FromDR();
	c += 1; WrW(0x7d3, (uint16) (RdW(0x7d3) + bonus));
	c += 2; WrW(0x7d5, FromDR());
	c += 1; ToDR(s.k);
	c += 7; WrW(0x7d1, RdW(0x3b0 + s.a) & 0xff);
	c += 7; WrW(0x7d2, RdW(0x4b6 + s.a) & 0xff);
	c += 3;
	if (!(RdW(0x7d2) < RdW(0x7d1)))
	{
		c += 4;
		WrW(0x7d2, RdW(0x7d1));
	}
	// the taker less white's cheapest there, the target less that
	c += 5;
	const uint16	w1 = RdW(0x7d1);
	const bool		under = s.k < w1;
	s.k = (uint16) (s.k - w1);
	if (!under)
	{
		c += 4;
		s.l = (uint16) (s.l - s.k);
		if (s.l & 0x8000) { c += 1; return; }
	}
	c += 1; FromDR();
	c += 3;
	const uint16	w2 = RdW(0x7d2);
	const bool		under2 = cdr < w2;
	ToDR((uint16) (cdr - w2));
	c += 1;
	if (!under2)
	{
		c += 3; FromDR();
		c += 2; WrW(0x7d3, (uint16) (RdW(0x7d3) - cdr));
	}
	CapInsert();
}

// 30ED: a plain capture of A from TRB
inline void CapPlain (void)
{
	s.l = RdW(0x63f + s.a);
	s.k = RdW(0x63f + s.trb);
	c += 9; ToDR(0);
	CapGain();
}

// 3265 / 3277 (via their HJMP or HCALL): a capture, or a move, touching the zone takes the bonus
inline bool InZone (void) { return (s.trb > 0x50 || s.a > 0x50); }
void CapPromo (bool capture)
{
	c += 3;
	if (!(s.trb > 0x50))
	{
		c += 3;
		if (!(s.a > 0x50))
		{
			if (capture) { c += 1; CapPlain(); }
			else c += 1;
			return;
		}
	}
	if (capture)
	{
		c += 4; s.l = RdW(0x63f + s.a);
	}
	else
	{
		c += 1; s.l = 0;
	}
	c += 4; s.k = RdW(0x63f + s.trb);
	c += 2; ToDR(RdW(0x7cf));
	c += 1;
	CapGain();
}

void CapRay (int dir, bool promo)
{
	s.tr = (uint16) dir;
	c += 2; WrW(0x7d4, 0);
	c += 2;
	s.a = s.trb;
	for (;;)
	{
		c += 5;
		s.a = (uint16) (s.a + dir);
		if (RdW(s.a))
			break;
		if (promo)
		{
			c += 1;
			CapPromo(false);
		}
		c += 6;
		if (RdW(0x539 + s.a) & 0xff)
		{
			c += 2; WrW(0x7d4, s.tr);
		}
	}
	c += 3;
	if (!(RdW(s.a) & 0x40)) { c += 1; return; }
	if (promo)
	{
		c += 1;
		CapPromo(true);
		return;
	}
	c += 1;
	CapPlain();
	c += 1;
}

// FALSE: the chip went back to its command wait
bool Captures (void)
{
	LAB_ENTER(0x301d);
	c += 1;
	Fill(0x6c2, 0x1a, 0);
	c += 1;
	for (s.trb = 0x15; s.trb != 0x6e; )
	{
		c += 4;
		if (RdW(s.trb) & 0x20)
		{
			c += 14;
			const uint32	idx = (uint32) (((RdW(s.trb) & 0x1e) | RdW(0x9e + s.trb)) >> 1);
			s.tr = 0x56e;
			const COp		*p = idx < 80 ? kCapTable[idx] : kCapToWait;
			if (idx >= 80)
				s.unknown = 1;
			if (p == kCapToWait)
				return (false);
			if (p)
			{
				for (; p->op; p++)
					switch (p->op)
					{
						case C_CAP:
						case C_KCAP:
							if (p->op == C_KCAP)
							{
								c += 6;
								if (RdW(0x121 + s.trb + p->off) & 0x80)
									break;
							}
							c += 2 + 3;
							s.a = (uint16) (s.trb + p->off);
							WrW(0x7d4, 0);
							c += 4;
							if (RdW(s.a) & 0x40)
							{
								c += 1;
								CapPlain();
							}
							c += 1;
							break;
						case C_PROMO:
						{
							c += 2; WrW(0x7cf, p->bonus);
							c += 2 + 3;
							s.a = (uint16) (s.trb + p->off);
							WrW(0x7d4, 0);
							c += 4;
							const uint16	v = RdW(s.a);
							if (v & 0xa0) { c += 1; break; }
							c += 3;
							c += 1;
							CapPromo((v & 0x40) != 0);
							break;
						}
						case C_RCAP:
							c += 2;
							CapRay(p->off, false);
							break;
						case C_RPROMO:
							c += 2; WrW(0x7cf, p->bonus);
							c += 2;
							CapRay(p->off, true);
							break;
					}
				c += 1;
			}
		}
		c += 6;
		s.trb++;
	}

	// a third choice sharing a square with each of the first two gives way to the fourth, or else the fifth
	c += 4;
	s.k = RdW(0x6cf); s.l = RdW(0x6d0);
	c += 4;
	if (s.k == RdW(0x6c5) || (c += 4, s.l == RdW(0x6c6)))
	{
		c += 4;
		if (s.k == RdW(0x6ca) || (c += 4, s.l == RdW(0x6cb)))
		{
			c += 4;
			s.k = RdW(0x6d4); s.l = RdW(0x6d5);
			c += 4;
			bool	use = true;
			if (s.k == RdW(0x6c5) || (c += 4, s.l == RdW(0x6c6)))
			{
				c += 4;
				if (s.k == RdW(0x6ca) || (c += 4, s.l == RdW(0x6cb)))
					use = false;
			}
			if (use)
			{
				c += 2; WrW(0x6cf, s.k);
				c += 2; WrW(0x6d0, s.l);
				c += 4; WrW(0x6cd, RdW(0x6d2));
				c += 4; WrW(0x6ce, RdW(0x6d3));
				c += 4; WrW(0x6d1, RdW(0x6d6));
				c += 1;
			}
			else
			{
				c += 4;
				s.k = RdW(0x6d9); s.l = RdW(0x6da);
				c += 4;
				bool	use5 = true;
				if (s.k == RdW(0x6c5) || (c += 4, s.l == RdW(0x6c6)))
				{
					c += 4;
					if (s.k == RdW(0x6ca) || (c += 4, s.l == RdW(0x6cb)))
						use5 = false;
				}
				if (use5)
				{
					c += 2; WrW(0x6cf, s.k);
					c += 2; WrW(0x6d0, s.l);
					c += 4; WrW(0x6cd, RdW(0x6d7));
					c += 4; WrW(0x6ce, RdW(0x6d8));
					c += 4; WrW(0x6d1, RdW(0x6db));
				}
			}
		}
	}

	// the first three records' from-squares and lines, in $1A4: 1, 2, 4
	Fill(0x1a4, 0x83, 0);
	static const struct { uint16 from, line, bit; } kLines[3] = { { 0x6c5, 0x6c7, 1 }, { 0x6ca, 0x6cc, 2 }, { 0x6cf, 0x6d1, 4 } };
	for (int i = 0; i < 3; i++)
	{
		c += 4;
		s.a = RdW(kLines[i].from);
		if (!s.a)
			break;
		if (i == 0) { c += 4; WrW(0x1a4 + s.a, 1); }
		else { c += 6; WrW(0x1a4 + s.a, RdW(0x1a4 + s.a) | kLines[i].bit); }
		c += 4;
		const uint16	dir = RdW(kLines[i].line);
		if (!dir)
			continue;
		s.k = dir;
		c += 1;
		for (;;)
		{
			c += 5;
			s.a = (uint16) (s.a + dir);
			if (RdW(s.a))
				break;
			if (i == 0) { c += 4; WrW(0x1a4 + s.a, 1); }
			else { c += 6; WrW(0x1a4 + s.a, RdW(0x1a4 + s.a) | kLines[i].bit); }
			c += 1;
		}
	}
	c += 1;
	return (true);
}

// ---- 33EC: black's moves. Each black piece's moves (promoting ones with a bonus per piece, $7CF) get a gain from
// the exchange map, cut where they'd leave white's best captures (301D's records) standing, and go into two
// lists: three 5-word records by score at $6DC (score, K, L, from, to; no two sharing a from- or to-square) and
// three 3-word ones by gain at $6EB (gain, from, to). $6DC starts as white's best gain less max($6C2, the second).

enum { BM_PSTEP = 1, BM_PRAY, BM_STEP, BM_RAY, BM_KSTEP };
struct BOp { int8 op; int8 off; uint8 bonus; };
const BOp	kBMToWait[] = { { 0, 0, 0 } };

const BOp	*kBMTable[80];	// data ROM $5BE, read from the dump

// n words copied up a record (4 instructions each)
inline void BmCopy (uint32 from, uint32 to, uint32 n)
{
	for (uint32 i = 0; i < n; i++)
	{
		c += 4;
		WrW(to + i, RdW(from + i));
	}
}

inline void BmRecord (uint32 at)
{
	c += 2; WrW(at, s.tr);
	c += 2; WrW(at + 1, s.k);
	c += 2; WrW(at + 2, s.l);
	c += 2; WrW(at + 3, s.trb);
	c += 2; WrW(at + 4, s.a);
}

// does the record at `at` share the move's from- or to-square? (4 words each test)
inline bool BmShares (uint32 at)
{
	c += 4;
	if (RdW(at + 3) == s.trb)
		return (true);
	c += 4;
	return (RdW(at + 4) == s.a);
}

// 342B on: the gain L less K, then the lists
void BmTail (void)
{
	c += 3;
	s.l = (uint16) (s.l - s.k);

	// what the move leaves of white's best capture: on one of their lines ($1A4 bits) that record is gone; the
	// piece moving away from a record's target takes it out too
	c += 6;
	if (!(RdW(0x1a4 + s.a) & 1))
	{
		c += 6;
		s.tr = RdW(0x6c3);
		if (RdW(0x6c6) != s.trb)
			goto line_done;
	}
	c += 6;
	if (!(RdW(0x1a4 + s.a) & 2))
	{
		c += 6;
		s.tr = RdW(0x6c8);
		if (RdW(0x6cb) != s.trb)
			goto first_check;
	}
	c += 6;
	if (!(RdW(0x1a4 + s.a) & 4))
	{
		c += 6;
		s.tr = RdW(0x6cd);
		if (RdW(0x6d0) != s.trb)
			goto first_check;
	}
	c += 1;
	s.tr = 0;
first_check:
	c += 4;
	if (RdW(0x6c6) == s.trb)
	{
		c += 4;
		if (RdW(0x6c5) != s.a)
		{
			c += 4;
			if (s.tr < RdW(0x6c4))
			{
				c += 1;
				s.tr = RdW(0x6c4);
			}
		}
	}
line_done:
	c += 5; WrW(0x7d0, (uint16) (RdW(0x6c3) - s.tr));
	c += 3;
	if (!(s.tr < s.k)) { c += 1; s.tr = s.k; }
	c += 5;
	s.tr = (uint16) (s.tr + RdW(0x7d0) + s.l);

	// the score list
	c += 1;
	if (!(s.tr & 0x8000) && (c += 1, s.tr != 0))
	{
		c += 3;
		const uint16	x3 = RdW(0x6e6);
		bool			in = false;
		if (!(s.tr < x3))
		{
			c += 1;
			if (s.tr != x3)
				in = true;
			else
			{
				c += 4;
				const uint16	l3 = RdW(0x6e8);
				if (!(s.l < l3))
				{
					c += 1;
					in = s.l != l3;
				}
			}
		}
		if (in)
		{
			// above the third: against the second, then the first (a tie goes on to the L)
			int	place = 3;
			c += 4;
			const uint16	x2 = RdW(0x6e1);
			if (!(s.tr < x2))
			{
				c += 1;
				bool	above2 = s.tr != x2;
				if (!above2)
				{
					c += 4;
					const uint16	l2 = RdW(0x6e3);
					if (!(s.l < l2))
					{
						c += 1;
						above2 = s.l != l2;
					}
				}
				if (above2)
				{
					place = 2;
					c += 4;
					const uint16	x1 = RdW(0x6dc);
					if (!(s.tr < x1))
					{
						c += 1;
						bool	above1 = s.tr != x1;
						if (!above1)
						{
							c += 4;
							const uint16	l1 = RdW(0x6de);
							if (!(s.l < l1))
							{
								c += 1;
								above1 = s.l != l1;
							}
						}
						if (above1)
							place = 1;
					}
				}
			}
			if (place == 3)
			{
				if (!BmShares(0x6dc) && !BmShares(0x6e1))
				{
					BmRecord(0x6e6);
					c += 1;
				}
			}
			else if (place == 2)
			{
				if (!BmShares(0x6dc))
				{
					if (!BmShares(0x6e1))
						BmCopy(0x6e1, 0x6e6, 5);
					BmRecord(0x6e1);
					c += 1;
				}
			}
			else
			{
				if (!BmShares(0x6dc))
				{
					if (BmShares(0x6e1))
						BmCopy(0x6dc, 0x6e1, 5);
					else
					{
						BmCopy(0x6e1, 0x6e6, 5);
						BmCopy(0x6dc, 0x6e1, 5);
						c += 1;
					}
				}
				BmRecord(0x6dc);
			}
		}
	}

	// the gain list
	c += 3;
	if (s.l & 0x8000) { c += 1; return; }
	c += 1;
	s.tr = s.l;
	c += 3;
	const uint16	y3 = RdW(0x6f1);
	if (s.l < y3 || (c += 1, s.l == y3)) { c += 1; return; }
	c += 4;
	const uint16	y2 = RdW(0x6ee);
	if (s.l < y2 || (c += 1, s.l == y2))
	{
		c += 2; WrW(0x6f1, s.tr);
		c += 2; WrW(0x6f2, s.trb);
		c += 2; WrW(0x6f3, s.a);
		c += 1;
		return;
	}
	c += 4;
	const uint16	y1 = RdW(0x6eb);
	if (s.l < y1 || (c += 1, s.l == y1))
	{
		BmCopy(0x6ee, 0x6f1, 3);
		c += 2; WrW(0x6ee, s.tr);
		c += 2; WrW(0x6ef, s.trb);
		c += 2; WrW(0x6f0, s.a);
		c += 1;
		return;
	}
	BmCopy(0x6ee, 0x6f1, 3);
	BmCopy(0x6eb, 0x6ee, 3);
	c += 2; WrW(0x6eb, s.tr);
	c += 2; WrW(0x6ec, s.trb);
	c += 2; WrW(0x6ed, s.a);
	c += 1;
}

// 3418: the move TRB to A: L = the target's value, K = what the mover would lose there (its value over white's part
// of the exchange)
void BmEval (void)
{
	s.k = 0;
	s.l = RdW(0x63f + s.a);
	s.tr = (uint16) (RdW(0x3b0 + s.a) >> 8);
	const uint16	v = RdW(0x63f + s.trb);
	c += 18;
	if (!(v < s.tr)) { c += 1; s.k = (uint16) (v - s.tr); }
	BmTail();
}

// 3579: a move touching black's zone (words up to $32) takes the bonus on both values, else plain
void BmPromo (void)
{
	c += 3;
	if (!(s.trb <= 0x32))
	{
		c += 3;
		if (!(s.a <= 0x32))
		{
			c += 1;
			BmEval();
			return;
		}
	}
	const uint16	bonus = RdW(0x7cf);
	s.l = (uint16) (RdW(0x63f + s.a) + bonus);
	s.tr = (uint16) (RdW(0x3b0 + s.a) >> 8);
	const uint16	v = (uint16) (RdW(0x63f + s.trb) + bonus);
	c += 7 + 7 + 8;
	if (v < s.tr) { c += 1; s.k = 0; }
	else s.k = (uint16) (v - s.tr);
	c += 2;
	BmTail();
}

// 35A0 / 35B0: a ray along $7D4, each empty square a move, then the white piece ending it
void BmRay (bool promo)
{
	const uint16	dir = RdW(0x7d4);
	c += 1;
	s.a = s.trb;
	for (;;)
	{
		c += 7;
		s.a = (uint16) (s.a + dir);
		const uint16	v = RdW(s.a);
		if (v & 0x8000) { c += 1; return; }
		c += 1;
		if (v)
		{
			c += 3;
			if (!(v & 0x20)) { c += 1; return; }
			c += 1;
			if (promo) BmPromo();
			else { BmEval(); c += 1; }
			return;
		}
		c += 1;
		if (promo) BmPromo(); else BmEval();
		c += 1;
	}
}

// FALSE: the chip went back to its command wait
bool BlackMoves (void)
{
	LAB_ENTER(0x33ec);
	c += 1;
	Fill(0x6dc, 0x18, 0);
	c += 6;
	s.a = RdW(0x6c2);
	if (s.a < RdW(0x6c8)) { c += 1; s.a = RdW(0x6c8); }
	c += 5; WrW(0x6dc, (uint16) (RdW(0x6c3) - s.a));
	c += 1;
	for (s.trb = 0x15; s.trb != 0x6e; )
	{
		c += 4;
		if (RdW(s.trb) & 0x40)
		{
			c += 14;
			const uint32	idx = (uint32) (((RdW(s.trb) & 0x1e) | RdW(0x9e + s.trb)) >> 1);
			s.tr = 0x5be;
			const BOp		*p = idx < 80 ? kBMTable[idx] : kBMToWait;
			if (idx >= 80)
				s.unknown = 1;
			if (p == kBMToWait)
				return (false);
			if (p)
			{
				for (; p->op; p++)
					switch (p->op)
					{
						case BM_PSTEP:
						{
							c += 2; WrW(0x7cf, p->bonus);
							c += 2 + 5;
							s.a = (uint16) (s.trb + p->off);
							if (RdW(s.a) & 0xc0) { c += 1; break; }
							c += 1;
							BmPromo();
							break;
						}
						case BM_PRAY:
							c += 2; WrW(0x7cf, p->bonus);
							c += 2; WrW(0x7d4, (uint16) (int16) p->off);
							c += 1;
							BmRay(true);
							break;
						case BM_RAY:
							c += 2; WrW(0x7d4, (uint16) (int16) p->off);
							c += 1;
							BmRay(false);
							break;
						case BM_KSTEP:
						case BM_STEP:
							if (p->op == BM_KSTEP)
							{
								c += 6;
								if (RdW(0x121 + s.trb + p->off) & 0x8000)
									break;
							}
							c += 6;
							s.a = (uint16) (s.trb + p->off);
							if (RdW(s.a) & 0xc0)
								break;
							c += 1;
							BmEval();
							break;
					}
				c += 1;
			}
		}
		c += 6;
		s.a = ++s.trb;
	}
	c += 1;
	return (true);
}

// ---- 37A4: black's choice. Each of the top three moves (while its score is positive) is played against the lists
// by 3903 into a 4-word outcome; the best by $99 - $9A + $9B stays in $99-$9C, and a white piece it takes has its
// attacks taken off the map at $5BC (high byte) by the piece's program (data ROM $60E).

enum { U_STEP = 1, U_RAY };
struct UOp { int8 op; int8 off; uint16 tbl; };
const UOp	kUnToWait[] = { { 0, 0, 0 } };

const UOp	*kUnTable[80];	// data ROM $60E, read from the dump

// 38FB: n words from `from` copied to from + delta (7 instructions each), with the caller's 4
inline void Move (uint32 from, int32 delta, uint32 n)
{
	c += 4;
	for (uint32 i = 0; i < n; i++)
	{
		s.tr = RdW(from + i);
		c += 6; WrW(from + i + delta, s.tr);
		c += 1;
	}
	c += 1;
	s.a = (uint16) (from + n);
	s.trb = (uint16) delta;
}

// 4 instructions: the word at `from` copied to `to`
inline void Word (uint32 from, uint32 to)
{
	c += 4; WrW(to, RdW(from));
}

inline void Clear0 (uint32 at)
{
	c += 2; WrW(at, 0);
}

// a white record's 3 words (gain, from, to) over the first
inline void WhiteFirst (uint32 rec)
{
	Word(rec, 0x6c3);
	Word(rec + 2, 0x6c5);
	Word(rec + 3, 0x6c6);
}

// 3903: the move in record 1 ($6DF -> $6E0) against the lists: the gain records it disturbs go, white's best capture
// left over, then the outcome: $99 = its K + L, $9A / $9B what each side takes next, $9C the score's margin
void Outcome (void)
{
	LAB_ENTER(0x3903);
	c += 1;
	Clear0(0x99); Clear0(0x9a); Clear0(0x9b); Clear0(0x9c);
	c += 4;
	s.k = RdW(0x6df);
	s.l = RdW(0x6e0);
	c += 4;
	if (s.k == RdW(0x6f2) || (c += 4, s.l == RdW(0x6f3)))
	{
		Clear0(0x6f1); Clear0(0x6f2); Clear0(0x6f3);
	}
	c += 4;
	if (s.k == RdW(0x6ec) || (c += 4, s.l == RdW(0x6ed)))
	{
		c += 4;
		if (s.k == RdW(0x6ef) || (c += 4, s.l == RdW(0x6f0)))
		{
			Word(0x6f1, 0x6eb); Clear0(0x6ee); Clear0(0x6f1);
			Word(0x6f2, 0x6ec); Clear0(0x6ef); Clear0(0x6f2);
			Word(0x6f3, 0x6ed); Clear0(0x6f0); Clear0(0x6f3);
		}
		else
		{
			for (uint32 w = 0x6eb; w < 0x6f1; w++)
				Word(w + 3, w);
			Clear0(0x6f1); Clear0(0x6f2); Clear0(0x6f3);
			c += 1;
		}
	}
	else
	{
		c += 4;
		if (s.k == RdW(0x6ef) || (c += 4, s.l == RdW(0x6f0)))
		{
			Word(0x6f1, 0x6ee); Clear0(0x6f1);
			Word(0x6f2, 0x6ef); Clear0(0x6f2);
			Word(0x6f3, 0x6f0); Clear0(0x6f3);
			c += 1;
		}
	}

	c += 3;
	if (!s.k && (c += 3, !s.l))
	{
		// no move: white's first record gives way to the next on another line
		c += 4;
		s.a = RdW(0x6c7);
		if (!s.a)
		{
			Word(0x6c2, 0x6c3);
			c += 3;
			if (!(RdW(0x6c2) < RdW(0x6c8)))
				goto outcome;
			WhiteFirst(0x6c8);
			c += 1;
			goto outcome;
		}
		c += 6;
		s.k = RdW(0x6c5);
		if (s.k != RdW(0x6ca) || (c += 4, s.a != RdW(0x6cc)))
		{
			WhiteFirst(0x6c8);
			c += 1;
		}
		else if (c += 4, s.k != RdW(0x6cf) || (c += 4, s.a != RdW(0x6d1)))
		{
			WhiteFirst(0x6cd);
			c += 1;
		}
		else
		{
			Clear0(0x6c3); Clear0(0x6c5); Clear0(0x6c6);
			c += 1;
		}
		goto outcome;
	}

	// a move K -> L: a white record whose line it lands on goes, one whose target it moves keeps only its bound, and
	// the best left becomes the first
	c += 6;
	if (RdW(0x1a4 + s.l) & 1)
	{
		Clear0(0x6c3); Clear0(0x6c5); Clear0(0x6c6);
	}
	else
	{
		c += 4;
		if (s.k != RdW(0x6c6))
			goto outcome;
		Word(0x6c4, 0x6c3); Clear0(0x6c5); Clear0(0x6c6);
		c += 1;
	}
	c += 6;
	if (!(RdW(0x1a4 + s.l) & 2))
	{
		c += 4;
		if (s.k == RdW(0x6cb))
		{
			Word(0x6c9, 0x6c8); Clear0(0x6ca); Clear0(0x6cb);
		}
		c += 5;
		if (RdW(0x6c3) < RdW(0x6c8))
			WhiteFirst(0x6c8);
	}
	c += 6;
	if (!(RdW(0x1a4 + s.l) & 4))
	{
		c += 4;
		if (s.k == RdW(0x6d0))
		{
			Word(0x6ce, 0x6cd); Clear0(0x6cf); Clear0(0x6d0);
		}
		c += 5;
		if (RdW(0x6c3) < RdW(0x6cd))
			WhiteFirst(0x6cd);
	}

outcome:
	// 3A22: $7D4 = the score, $7D2 = K, $99 = K + L; $7D0 = black's best gain less the first not touched by white's
	// best capture
	Word(0x6dc, 0x7d4);
	Word(0x6dd, 0x7d2);
	c += 4; WrW(0x99, (uint16) (RdW(0x6dd) + RdW(0x6de)));
	c += 4;
	s.k = RdW(0x6c5);
	s.l = RdW(0x6c6);
	c += 4;
	s.a = RdW(0x6eb);
	WrW(0x7d0, s.a);
	{
		int	i = 0;
		for (;;)
		{
			const uint32	rec = 0x6eb + i * 3;
			if (i)
			{
				c += 2;
				s.a = RdW(rec);
			}
			c += 4;
			if (s.l != RdW(rec + 1))
			{
				c += 4;
				if (s.k != RdW(rec + 2))
					break;
			}
			if (++i == 3)
			{
				c += 1;
				s.a = 0;
				break;
			}
		}
	}
	c += 4; WrW(0x7d0, (uint16) (RdW(0x7d0) - s.a));
	Word(0x6c3, 0x7d6);
	c += 5;
	if ((uint16) (RdW(0x6c3) + RdW(0x7d0)) < RdW(0x7d2))
	{
		c += 6; WrW(0x9c, (uint16) (RdW(0x7d4) - RdW(0x7d6)));
		Word(0x7d2, 0x6c3); Clear0(0x6c5); Clear0(0x6c6);
		c += 1;
	}
	else
	{
		c += 6; WrW(0x9c, (uint16) (RdW(0x7d4) - RdW(0x7d2)));
		c += 4;
		s.k = RdW(0x6c5);
		s.l = RdW(0x6c6);
		c += 4;
		if (s.l == RdW(0x6ec) || (c += 4, s.k == RdW(0x6ed)))
		{
			Word(0x6c3, 0x9a);
			c += 4;
			if (s.l == RdW(0x6ef) || (c += 4, s.k == RdW(0x6f0)))
			{
				c += 4;
				if (s.l == RdW(0x6f2) || (c += 4, s.k == RdW(0x6f3)))
				{
					c += 1;
					return;
				}
				Word(0x6f1, 0x9b);
				c += 1;
				return;
			}
			Word(0x6ee, 0x9b);
			c += 1;
			return;
		}
	}

	// 3A9F: black's best gain against white's next, with black's next gain not from the same square in $7D4
	c += 2;
	s.l = RdW(0x6ed);
	Word(0x6c3, 0x7d0);
	Word(0x6eb, 0x7d2);
	c += 2;
	s.a = RdW(0x6ee);
	c += 4;
	if (s.l == RdW(0x6f0))
	{
		c += 2;
		s.a = RdW(0x6f1);
		c += 4;
		if (s.l == RdW(0x6f3))
		{
			c += 1;
			s.a = 0;
		}
	}
	c += 2; WrW(0x7d4, s.a);
	c += 4;
	const uint16	g = RdW(0x7d2);
	if (g < s.a || (c += 3, (uint16) (g - s.a) < RdW(0x7d0)))
	{
		Word(0x7d0, 0x9a);
		Word(0x7d2, 0x9b);
		c += 1;
		return;
	}
	Clear0(0x9a);
	Word(0x7d4, 0x9b);
	c += 1;
}

// 385C: K off the map at $5BC on square A + off
inline void Unmark (int off)
{
	const uint32	at = (uint32) (0x5bc + off + s.a);
	c += 5; WrW(at, (uint16) (RdW(at) - s.k));
}

// 3861: a ray from A along dir, through what data ROM tbl[type] lets pass
void UnmarkRay (int dir, uint32 tbl)
{
	c += 1;
	s.l = s.a;
	for (;;)
	{
		c += 3;
		s.a = (uint16) (s.a + dir);
		Unmark(0);
		c += 4;
		const uint16	v = RdW(s.a);
		if (!v)
			continue;
		c += 1;
		if (v & 0x8000)
			break;
		c += 8;
		const uint16	pass = (uint16) (Rom(tbl + ((v & 0x3e) >> 1)) - 1);
		if (pass & 0x8000)
			break;
		c += 1;
		if (pass)
			continue;
		c += 3;
		s.a = (uint16) (s.a + dir);
		Unmark(0);
		break;
	}
	c += 2;
	s.a = s.l;
}

// a 16-bit difference's sign: the firmware's JS0B after SUB
inline bool Below (uint16 x, uint16 y) { return (((uint16) (x - y)) & 0x8000) != 0; }

// FALSE: the chip went back to its command wait
bool BlackChoice (void)
{
	LAB_ENTER(0x37a4);
	c += 1;
	Move(0x6dc, 0x18, 0x18);
	Move(0x6c2, 0x4a, 0x1a);
	Outcome();
	Move(0x99, 0x74e, 4);
	c += 4;
	if (!(RdW(0x6e1) & 0x8000) && (c += 1, RdW(0x6e1)))
	{
		Move(0x6f4, -0x18, 0x18);
		Move(0x70c, -0x4a, 0x1a);
		Move(0x6e1, -5, 5);
		Outcome();
		Move(0x99, 0x752, 4);
		c += 4;
		if (!(RdW(0x6e6) & 0x8000) && (c += 1, RdW(0x6e6)))
		{
			Move(0x6f4, -0x18, 0x18);
			Move(0x70c, -0x4a, 0x1a);
			Move(0x6e6, -10, 5);
			Outcome();
			Move(0x99, 0x756, 4);
		}
	}
	Move(0x6f4, -0x18, 0x18);
	Move(0x70c, -0x4a, 0x1a);
	c += 8; WrW(0x7d0, (uint16) (RdW(0x7e7) - RdW(0x7e8) + RdW(0x7e9)));
	c += 8; WrW(0x7d2, (uint16) (RdW(0x7eb) - RdW(0x7ec) + RdW(0x7ed)));
	c += 8; WrW(0x7d4, (uint16) (RdW(0x7ef) - RdW(0x7f0) + RdW(0x7f1)));

	// the best of the three: the first unless a later one's sum beats it. zb is B's zero flag from the last test,
	// which 3846's JZB reads after its AND on A
	int		best = 1;
	bool	zb;
	c += 4;
	const uint16	r2 = RdW(0x6e1), r3 = RdW(0x6e6);
	if ((r2 & 0x8000) || (c += 1, !r2))
		zb = !r2;
	else
	{
		c += 7;
		if (Below(RdW(0x7d0), RdW(0x7d2)))
			best = 2;
		const uint16	lead = RdW(best == 2 ? 0x7d2 : 0x7d0);
		c += 4;
		if ((r3 & 0x8000) || (c += 1, !r3))
			zb = !r3;
		else
		{
			c += 7;
			const uint16	d = (uint16) (lead - RdW(0x7d4));
			if (d & 0x8000)
				best = 3;
			zb = !d;
		}
	}
	if (best == 1)
	{
		Word(0x7e7, 0x99); Word(0x7e8, 0x9a); Word(0x7e9, 0x9b); Word(0x7ea, 0x9c);
		c += 2 + 1;
		s.a = RdW(0x6e0);
	}
	else if (best == 2)
	{
		Word(0x7eb, 0x99); Word(0x7ec, 0x9a); Word(0x7ed, 0x9b); Word(0x7ee, 0x9c);
		c += 2;
		s.a = RdW(0x6e5);
	}
	else
		s.a = RdW(0x6ea);

	// 3846: a white piece on the target loses its attacks
	c += 2;
	if (zb) { c += 1; return (true); }
	c += 4;
	if (!(RdW(s.a) & 0x20)) { c += 1; return (true); }
	c += 15;
	const uint32	idx = (uint32) (((RdW(s.a) & 0x1e) | RdW(0x9e + s.a)) >> 1);
	s.tr = 0x60e;
	s.k = 0x100;
	const UOp		*p = idx < 80 ? kUnTable[idx] : kUnToWait;
	if (idx >= 80)
		s.unknown = 1;
	if (p == kUnToWait)
		return (false);
	if (p)
		for (; p->op; p++)
			if (p->op == U_STEP)
			{
				c += 2;
				Unmark(p->off);
			}
			else
			{
				c += 3;
				s.tr = (uint16) (int16) p->off;
				s.trb = p->tbl;
				UnmarkRay(p->off, p->tbl);
			}
	c += 1;
	return (true);
}

// ---- 1295: the kings' shelters. Each of a king's 8 neighbours (black's at $93, white's at $94) adds a data ROM
// value ($65E ahead, $673 beside, $688 behind) by its attack balance (clamped 0-6, +7 on its own piece, +14 on the
// enemy's) to $7F3 / $7F4, and room ($7F5 / $7F6, from 4 in check or 14) if it's neither own nor attacked.

struct KBlock { int8 d; uint16 tbl; uint8 inc; };
KBlock		kShelter[2][8];	// read from the dump

void Shelter (bool white)
{
	const uint32	score = white ? 0x7f4 : 0x7f3, room = white ? 0x7f6 : 0x7f5;
	const uint16	own = white ? 0x20 : 0x40, enemy = white ? 0x00ff : 0xff00;
	c += 9;
	s.trb = RdW(white ? 0x94 : 0x93);
	uint16	start = 4;
	if (!(RdW(0x5bc + s.trb) & enemy)) { c += 1; start = 14; }
	if (white) s.l = start; else s.k = start;
	c += 2; WrW(room, start);
	for (int i = 0; i < 8; i++)
	{
		const KBlock	&b = kShelter[white][i];
		const uint32	sq = (uint32) (s.trb + b.d);
		c += 5;
		if (RdW(sq) & 0x8000)
			continue;
		const uint16	m = RdW(0x5bc + sq);
		const int		bal = white ? (m & 0xff) - (m >> 8) : (m >> 8) - (m & 0xff);
		c += 11;
		s.tr = 3;
		uint16			a = (uint16) (bal + 3);
		if (a & 0x8000) { c += 1; a = 0; }
		c += 4;
		s.tr = 6;
		if (!(a < 6)) { c += 1; a = 6; }
		c += 5;
		const uint16	piece = RdW(sq);
		if (piece)
		{
			c += 5;
			s.tr = 7;
			a += 7;
			if (!(piece & own)) { c += 1; a += 7; }
		}
		s.a = a;
		c += 7; WrW(score, (uint16) (RdW(score) + Rom(b.tbl + a)));
		c += 6;
		if (piece & own)
			continue;
		c += 6;
		if (m & enemy)
			continue;
		c += 4; WrW(room, (uint16) (RdW(room) + b.inc));
	}
}

// $9D = 8 x white's shelter / room less the same for black (data ROM $000-$010: 32768 / n)
bool Shelters (void)
{
	c += 1;
	c += 2; WrW(0x7f3, 0);
	c += 2; WrW(0x7f4, 0);
	Shelter(false);
	Shelter(true);
	uint16	m, n, r;
	c += 6;
	s.k = (uint16) (RdW(0x7f4) << 3);
	c += 6;
	s.tr = 0x10;
	r = RdW(0x7f6);
	if (!(r < 0x10)) { c += 1; r = 0x10; }
	s.l = Rom(r);
	MulMN(s.k, s.l, m, n);
	c += 8; WrW(0x9d, m);
	c += 6;
	s.k = (uint16) (RdW(0x7f3) << 3);
	c += 6;
	r = RdW(0x7f5);
	if (!(r < 0x10)) { c += 1; r = 0x10; }
	s.l = Rom(r);
	MulMN(s.k, s.l, m, n);
	s.a = (uint16) (RdW(0x9d) - m);
	c += 9; WrW(0x9d, s.a);
	c += 1;
	return (true);
}

// ---- 012A: the result. $99-$9B less one (not below 0); $96 = 2 x old $97 + 16 x ($99 - $9A + $9B) + $9D + $98 / 24
// - $9C / 2 through the multiplier, $97 the same less 2 x $9C. 0176 ($0F) turns both round after.
inline uint16 MulM (uint16 k, uint16 l) { uint16 m, n; MulMN(k, l, m, n); return (m); }
inline uint16 MulN (uint16 k, uint16 l) { uint16 m, n; MulMN(k, l, m, n); return (n); }

void Score (void)
{
	c += 1;
	c += 1;
	s.tr = 1;
	for (uint32 w = 0x99; w <= 0x9b; w++)
	{
		c += 4;
		s.a = (uint16) (RdW(w) - 1);
		if (!RdW(w)) { c += 1; s.a = 0; }
		c += 1; WrW(w, s.a);
	}
	c += 1;
	s.a = 0;
	static const struct { uint16 at, l; } kTerms[4] = { { 0x97, 2 }, { 0x99, 0x10 }, { 0x9a, 0xfff0 }, { 0x9b, 0x10 } };
	for (int i = 0; i < 4; i++)
	{
		c += 7;
		s.k = RdW(kTerms[i].at);
		s.l = kTerms[i].l;
		s.a = (uint16) (s.a + Shr1(MulN(s.k, s.l)));
	}
	c += 2;
	s.a = (uint16) (s.a + RdW(0x9d));
	c += 6;
	s.k = RdW(0x98);
	s.l = 0x555;
	s.a = (uint16) (s.a + MulM(s.k, s.l));
	c += 1;
	s.tr = s.a;
	c += 6;
	s.k = RdW(0x9c);
	s.l = 0xc000;
	s.a = (uint16) (s.a + MulM(s.k, s.l));
	c += 2; WrW(0x96, s.a);
	c += 1;
	s.a = s.tr;
	c += 7;
	s.l = 0xfffe;
	s.a = (uint16) (s.a + Shr1(MulN(s.k, s.l)));
	c += 2; WrW(0x97, s.a);
	c += 1;
}

void ScoreTurned (void)
{
	c += 1;
	Score();
	c += 4; WrW(0x96, (uint16) -RdW(0x96));
	c += 3; WrW(0x97, (uint16) -RdW(0x97));
}

// The whole evaluation, from the call the dispatch lands on. FALSE: the chip went back to its command wait.
bool Evaluate (bool turned)
{
	if (turned)
		Flip();
	KingRings();
	PawnFiles(0x7bd, 0x40);
	PawnFiles(0x7c6, 0x20);
	Pinners(false);
	Pinners(true);
	if (!AttackMaps())
		return (false);
	PieceValues();
	ValueLists();
	if (!Support(false) || !Support(true))
		return (false);
	Exchange();
	if (!Mobility(false) || !Mobility(true))
		return (false);
	Material();
	ValueLists();
	if (!Support(false) || !Support(true))
		return (false);
	Exchange2();
	if (!Threats(false) || !Threats(true))
		return (false);
	Exchange3();
	Control();
	if (!Captures())
		return (false);
	if (!BlackMoves())
		return (false);
	if (!BlackChoice())
		return (false);
	Shelters();
	if (turned)
		ScoreTurned();
	else
		Score();
	c += 1;		// LJMP to the wait
	return (true);
}
