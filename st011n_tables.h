/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

// The native ST011's piece programs, read from the firmware dump when the chip is attached: each data ROM
// table of handlers is followed into the program, whose calls of the step and ray routines above (with
// their arguments, in the firmware's order) become the ops those routines run. Included once by st011n.cpp.

const uint8	*image_prog;	// the dump's program, 3 bytes a word

inline uint32 Ins (uint32 pc)
{
	const uint8	*p = image_prog + (pc & 0x3fff) * 3;
	return (p[0] | (p[1] << 8) | ((uint32) p[2] << 16));
}

inline bool IsLd (uint32 pc, uint32 dst) { const uint32 op = Ins(pc); return ((op >> 22) == 3 && (op & 15) == dst); }
inline uint16 LdV (uint32 pc) { return ((uint16) (Ins(pc) >> 6)); }
inline uint32 Brch (uint32 pc) { return ((Ins(pc) >> 13) & 0x1ff); }
inline bool IsCall (uint32 pc) { return ((Ins(pc) >> 22) == 2 && (Brch(pc) == 0x140 || Brch(pc) == 0x141)); }
inline bool IsJump (uint32 pc) { return ((Ins(pc) >> 22) == 2 && (Brch(pc) == 0x100 || Brch(pc) == 0x101)); }

// LJMP/LCALL stay below $2000, HJMP/HCALL above; the rest keep PC's half
inline uint32 Target (uint32 pc)
{
	const uint32	op = Ins(pc), b = (op >> 13) & 0x1ff;
	const uint32	jp = ((pc + 1) & 0x2000) | ((op & 3) << 11) | ((op >> 2) & 0x7ff);
	if (b == 0x100 || b == 0x140)
		return (jp & 0x1fff);
	if (b == 0x101 || b == 0x141)
		return (jp | 0x2000);
	return (jp);
}

// a signed byte argument, as a 16-bit immediate holds it; FALSE if it doesn't fit
inline bool Arg (uint16 v, int8 &out)
{
	const int16	x = (int16) v;
	out = (int8) x;
	return (x >= -128 && x <= 127);
}

// Room for one kind of op lists: each routine walked once, its list kept with its address.
template <typename T, uint32 N, uint32 L = 128>
struct Pool
{
	T		v[N];
	uint32	used;
	uint32	from[L];
	const T	*list[L];
	uint32	lists;

	void Clear (void)
	{
		used = lists = 0;
	}

	const T *Find (uint32 pc) const
	{
		for (uint32 i = 0; i < lists; i++)
			if (from[i] == pc)
				return (list[i]);
		return (NULL);
	}

	// ops[0..n) and the terminator; NULL if there's no room
	const T *Put (uint32 pc, const T *ops, uint32 n, const T &end)
	{
		if (used + n + 1 > N || lists == L)
			return (NULL);
		T	*p = v + used;
		for (uint32 i = 0; i < n; i++)
			p[i] = ops[i];
		p[n] = end;
		used += n + 1;
		from[lists] = pc;
		list[lists++] = p;
		return (p);
	}
};

// ---- the generator's programs (data ROM $786): "LD #off -> A; CALL step" and "LD #dir -> TR; CALL ray" pairs
// up to the jump back to its loop at 3AEF

Pool<Op, 256>	gPool;

bool WalkGen (uint32 pc, Op *ops, uint32 &n)
{
	for (n = 0; n < 31; n++, pc += 2)
	{
		if (IsJump(pc))
			return (Target(pc) == 0x3aef);
		if (!IsCall(pc + 1))
			return (false);
		const uint32	h = Target(pc + 1);
		uint8			op = 0;
		if (IsLd(pc, 1))
			op = (h == 0x3b0f) ? G_STEP : (h == 0x3b15) ? G_STEPZ : (h == 0x3b20) ? G_STEPB : (h == 0x3b2b) ? G_PAWN :
				 (h == 0x3b35) ? G_KNIGHT : 0;
		else if (IsLd(pc, 3))
			op = (h == 0x3b42) ? G_FREE : (h == 0x3b4e) ? G_FWD : (h == 0x3b63) ? G_BACK : (h == 0x3b7c) ? G_LANCE : 0;
		if (!op || !Arg(LdV(pc), ops[n].arg))
			return (false);
		ops[n].op = op;
	}
	return (false);
}

bool BuildGen (void)
{
	static const Op	end = { 0, 0 };
	gPool.Clear();
	for (uint32 i = 0; i < 80; i++)
	{
		const uint32	e = Rom(0x786 + i) & 0x3fff;
		const Op		*&slot = kGen[i >> 4][i & 15];
		if (!e)
			slot = gToWait;
		else if (e == 0x3aef)
			slot = NULL;
		else if ((i & 15) == 14)
			slot = gKingMark;		// the king's own loop, GKing's
		else if (!(slot = gPool.Find(e)))
		{
			Op		ops[32];
			uint32	n;
			if (!WalkGen(e, ops, n) || !(slot = gPool.Put(e, ops, n, end)))
				return (false);
		}
	}
	return (true);
}

// ---- 7D6's captures of a single checking piece (data ROM $7D6): "LD #off -> A; CALL 3DAB" or "LD #dir -> TR;
// CALL 3E1F", then the JNZB to the capture code, up to the jump back to its loop at 3CE9

Pool<Cap, 96>	cPool;

inline bool IsBranch (uint32 pc) { return ((Ins(pc) >> 22) == 2 && !IsJump(pc) && !IsCall(pc)); }

bool WalkCap (uint32 pc, Cap *ops, uint32 &n)
{
	for (n = 0; n < 15; n++, pc += 3)
	{
		if (IsJump(pc))
			return (Target(pc) == 0x3ce9);
		const uint32	h = IsCall(pc + 1) ? Target(pc + 1) : 0;
		if (IsLd(pc, 1) && h == 0x3dab)
			ops[n].ray = 0;
		else if (IsLd(pc, 3) && h == 0x3e1f)
			ops[n].ray = 1;
		else
			return (false);
		if (!IsBranch(pc + 2))
			return (false);
		const uint32	t = Target(pc + 2);
		ops[n].how = (t == 0x3dc0) ? E_PLAIN : (t == 0x3db1) ? E_ZONE : (t == 0x3dcb) ? E_ZONEB : (t == 0x3de5) ? E_PAWN :
					 (t == 0x3e02) ? E_KNIGHT : 0;
		if (!ops[n].how || !Arg(LdV(pc), ops[n].arg))
			return (false);
	}
	return (false);
}

bool BuildCap (void)
{
	static const Cap	end = { 0, 0, 0 };
	cPool.Clear();
	for (uint32 i = 0; i < 16; i++)
	{
		const uint32	e = Rom(0x7d6 + i) & 0x3fff;
		const Cap		*&slot = kCap[i];
		if (!e)
			slot = cToWait;
		else if (e == 0x3ce9)
			slot = cNone;
		else if (IsLd(e, 1) && IsCall(e + 1) && IsJump(e + 2) && Target(e + 2) != 0x3ce9)
			slot = cSlider;		// on into the other table's loop
		else if (!(slot = cPool.Find(e)))
		{
			Cap		ops[16];
			uint32	n;
			if (!WalkCap(e, ops, n) || !(slot = cPool.Put(e, ops, n, end)))
				return (false);
		}
	}
	return (true);
}

// ---- 7E5's answers to a ranging check (data ROM $7E5): step and ray calls up to the jump back to its loop at 3D12;
// the lance's code is inline

Pool<Op, 96>	bPool;

bool WalkBlock (uint32 pc, Op *ops, uint32 &n)
{
	for (n = 0; n < 15; n++, pc += 2)
	{
		if (IsJump(pc))
			return (Target(pc) == 0x3d12);
		if (!IsCall(pc + 1))
			return (false);
		const uint32	h = Target(pc + 1);
		uint8			op = 0;
		if (IsLd(pc, 1))
			op = (h == 0x3e2a) ? B_STEP : (h == 0x3e2e) ? B_STEPZ : (h == 0x3e36) ? B_STEPB : (h == 0x3e3e) ? B_PAWN :
				 (h == 0x3e48) ? B_KNIGHT : 0;
		else if (IsLd(pc, 3))
			op = (h == 0x3e52) ? B_FREE : (h == 0x3e5f) ? B_FWD : (h == 0x3e71) ? B_BACK : 0;
		if (!op || !Arg(LdV(pc), ops[n].arg))
			return (false);
		ops[n].op = op;
	}
	return (false);
}

bool BuildBlock (void)
{
	static const Op	end = { 0, 0 };
	bPool.Clear();
	for (uint32 i = 0; i < 16; i++)
	{
		const uint32	e = Rom(0x7e5 + i) & 0x3fff;
		const Op		*&slot = kBlock[i];
		if (!e)
			slot = gToWait;
		else if (e == 0x3d12)
			slot = bNone;
		else if (Ins(e) == 0x000001)
			slot = bLance;		// TRB->A: the lance's own ray
		else if (!(slot = bPool.Find(e)))
		{
			Op		ops[16];
			uint32	n;
			if (!WalkBlock(e, ops, n) || !(slot = bPool.Put(e, ops, n, end)))
				return (false);
		}
	}
	return (true);
}

// ---- $09's takers of the check (data ROM $6BB), inline: a step "LD #off -> B" (4 words) or a ray "LD #dir -> TR"
// (9 words), up to the jump back to its loop at 191D

Pool<Hit, 96>	mPool;

bool WalkHit (uint32 pc, Hit *ops, uint32 &n)
{
	for (n = 0; n < 15; n++)
	{
		if (IsJump(pc))
			return (Target(pc) == 0x191d);
		if (IsLd(pc, 2) && IsBranch(pc + 3))
		{
			ops[n].ray = 0;
			if (!Arg(LdV(pc), ops[n].arg))
				return (false);
			pc += 4;
		}
		else if (IsLd(pc, 3) && IsLd(pc + 1, 2) && IsBranch(pc + 5) && IsBranch(pc + 7))
		{
			ops[n].ray = 1;
			if (!Arg(LdV(pc), ops[n].arg))
				return (false);
			pc += 9;
		}
		else
			return (false);
	}
	return (false);
}

bool BuildHit (void)
{
	static const Hit	end = { 2, 0 };
	mPool.Clear();
	for (uint32 i = 0; i < 16; i++)
	{
		const uint32	e = Rom(0x6bb + i) & 0x3fff;
		const Hit		*&slot = kHit[i];
		if (!e)
			slot = mToWait;
		else if (e == 0x191d)
			slot = mNone;
		else if (IsLd(e, 1) && IsCall(e + 1))
			slot = mOther;		// into $0B's code
		else if (!(slot = mPool.Find(e)))
		{
			Hit		ops[16];
			uint32	n;
			if (!WalkHit(e, ops, n) || !(slot = mPool.Put(e, ops, n, end)))
				return (false);
		}
	}
	return (true);
}

// ---- $0B's checking moves (data ROM $6CA) and $0C's with the discovery lines (data ROM $736): step calls "LD #off
// -> A; [LD #mark -> TR;] CALL", ray calls "LD #dir -> TR; CALL", up to the jump back to the loop

Pool<KOp, 320>	kPool;

// $0B's: the lance's code is inline ("LD #dir -> TR; TRB->A; JMP") and ends the program
bool WalkChkB (uint32 pc, KOp *ops, uint32 &n)
{
	for (n = 0; n < 15; n++, pc += 2)
	{
		if (IsJump(pc))
			return (Target(pc) == 0x1b09);
		ops[n].mark = 0;
		if (IsLd(pc, 3) && Ins(pc + 1) == 0x000001 && IsJump(pc + 2))
		{
			ops[n].op = K_LANCE;
			ops[n].arg = 0;
			n++;
			return (true);
		}
		if (!IsCall(pc + 1))
			return (false);
		const uint32	h = Target(pc + 1);
		uint8			op = 0;
		if (IsLd(pc, 1))
			op = (h == 0x1b85) ? K_STEP : (h == 0x1b8b) ? K_STEPZ : (h == 0x1b9b) ? K_PAWN : (h == 0x1ba7) ? K_KNIGHT : 0;
		else if (IsLd(pc, 3))
			op = (h == 0x1bb2) ? K_FREE : (h == 0x1bbe) ? K_FWD : (h == 0x1bd6) ? K_BACK : 0;
		if (!op || !Arg(LdV(pc), ops[n].arg))
			return (false);
		ops[n].op = op;
	}
	return (false);
}

bool WalkChkC (uint32 pc, KOp *ops, uint32 &n)
{
	for (n = 0; n < 15; n++)
	{
		if (IsJump(pc))
			return (Target(pc) == 0x1cee);
		ops[n].mark = 0;
		uint8	op = 0;
		if (IsLd(pc, 1))
		{
			const uint32	call = IsLd(pc + 1, 3) ? pc + 2 : pc + 1;
			if (call == pc + 2)
			{
				if (LdV(pc + 1) > 0xff)
					return (false);
				ops[n].mark = (uint8) LdV(pc + 1);
			}
			if (!IsCall(call))
				return (false);
			const uint32	h = Target(call);
			op = (h == 0x1d86) ? K_STEP : (h == 0x1d94) ? K_STEPZ : (h == 0x1db2) ? K_PAWN : (h == 0x1dcc) ? K_KNIGHT : 0;
			if (!Arg(LdV(pc), ops[n].arg))
				return (false);
			pc = call + 1;
		}
		else if (IsLd(pc, 3) && IsCall(pc + 1))
		{
			const uint32	h = Target(pc + 1);
			op = (h == 0x1de3) ? K_FREE : (h == 0x1dfd) ? K_FWD : (h == 0x1e2c) ? K_BACK : (h == 0x1e6c) ? K_LANCE : 0;
			if (!Arg(LdV(pc), ops[n].arg))
				return (false);
			pc += 2;
		}
		if (!op)
			return (false);
		ops[n].op = op;
	}
	return (false);
}

bool BuildChk (void)
{
	static const KOp	end = { 0, 0, 0 };
	kPool.Clear();
	for (uint32 w = 0; w < 2; w++)
		for (uint32 i = 0; i < 80; i++)
		{
			const uint32	e = Rom((w ? 0x736 : 0x6ca) + i) & 0x3fff;
			const KOp		*&slot = (w ? kChkC : kChkB)[i >> 4][i & 15];
			if (!e)
				slot = kToWait;
			else if (e == (w ? 0x1cee : 0x1b09))
				slot = NULL;
			else if (!(slot = kPool.Find(e)))
			{
				KOp		ops[16];
				uint32	n = 1;
				if (w && (i & 15) == 14)
					ops[0].op = K_KING, ops[0].arg = 0, ops[0].mark = 0;	// the king's own code
				else if (!(w ? WalkChkC : WalkChkB)(e, ops, n))
					return (false);
				if (!(slot = kPool.Put(e, ops, n, end)))
					return (false);
			}
		}
	return (true);
}

// ---- the attack maps' programs (data ROM $191: black's 16 types, then white's): an inline mark of A + off (12 words,
// "LD #($121 + off) -> B" first) or "LD #dir -> TR; CALL ray", up to the jump back to the loop at 045D

Pool<AOp, 160>	aPool;

bool WalkAttack (uint32 pc, AOp *ops, uint32 &n)
{
	for (n = 0; n < 15; n++)
	{
		if (IsJump(pc))
			return (Target(pc) == 0x045d);
		if (IsLd(pc, 2) && LdV(pc) >= 0x100 && LdV(pc) < 0x140 && IsLd(pc + 3, 2))
		{
			ops[n].op = A_MARK;
			ops[n].arg = (int8) (LdV(pc) - 0x121);
			pc += 12;
		}
		else if (IsLd(pc, 3) && IsCall(pc + 1))
		{
			ops[n].op = A_RAY;
			if (!Arg(LdV(pc), ops[n].arg))
				return (false);
			pc += 2;
		}
		else
			return (false);
	}
	return (false);
}

bool BuildAttack (void)
{
	static const AOp	end = { 0, 0 };
	aPool.Clear();
	for (uint32 i = 0; i < 32; i++)
	{
		const uint32	e = Rom(0x191 + i) & 0x3fff;
		const AOp		*&slot = kAttack[i];
		if (!e)
			slot = aToWait;
		else if (!(slot = aPool.Find(e)))
		{
			AOp		ops[16];
			uint32	n;
			if (!WalkAttack(e, ops, n) || !(slot = aPool.Put(e, ops, n, end)))
				return (false);
		}
	}
	return (true);
}

// ---- 07F1 / 0A6B's support programs (data ROM $1C6 black, $29B white): calls of a full mark or a conditional count,
// inline full marks (14 words) and counts (6 words), x-ray rays "LD #d -> DR; LD #t -> TR; CALL", up to the loop

Pool<SOp, 640>	sPool;

// a called helper: a full mark ('M', its map) or a count on the pinner map's condition ('C', its map); 0 if neither
inline char SupHelper (uint32 h, uint16 &map)
{
	if (!IsLd(h, 2))
		return (0);
	map = LdV(h);
	if (IsLd(h + 3, 2) && LdV(h + 3) == 0x00ff)
		return ('M');
	if ((Ins(h + 3) >> 22) == 0 && (Ins(h + 5) >> 22) == 2)
		return ('C');
	return (0);
}

bool WalkSupport (uint32 pc, uint32 loop, uint16 bmap, uint16 bcnt, uint16 bpin, SOp *ops, uint32 &n)
{
	for (n = 0; n < 31; n++)
	{
		ops[n].tab = 0;
		if ((Ins(pc) >> 22) == 2)
		{
			if (IsJump(pc))
				return (Target(pc) == loop);
			if (!IsCall(pc))
				return (false);
			uint16		map;
			const char	k = SupHelper(Target(pc), map);
			if (!k)
				return (false);
			ops[n].op = (k == 'M') ? S_CALLMARK : S_COND;
			ops[n].off = (int8) (uint16) (map - (k == 'M' ? bmap : bpin));
			pc += 1;
			continue;
		}
		if (IsLd(pc, 6))
		{
			ops[n].op = S_XRAY;
			if (!Arg(LdV(pc), ops[n].off))
				return (false);
			ops[n].tab = LdV(pc + 1);
			pc += 3;
			continue;
		}
		if (!IsLd(pc, 2))
			return (false);
		const uint16	v3 = LdV(pc + 3);
		if (v3 == 0x00ff)
		{
			ops[n].op = S_MARK;
			ops[n].off = (int8) (uint16) (LdV(pc) - bmap);
			pc += 14;
		}
		else if (v3 == 0x0001 || v3 == 0x0100)
		{
			ops[n].op = S_COUNT;
			ops[n].off = (int8) (uint16) (LdV(pc) - bcnt);
			pc += 6;
		}
		else
			return (false);
	}
	return (false);
}

bool BuildSupport (void)
{
	static const SOp	end = { 0, 0, 0 };
	static const struct { uint32 table, loop; uint16 bmap, bcnt, bpin; } kSide[2] =
	{
		{ 0x1c6, 0x081b, 0x1a4, 0x539, 0x433 },
		{ 0x29b, 0x0a8f, 0x227, 0x539, 0x4b6 }
	};
	sPool.Clear();
	for (uint32 w = 0; w < 2; w++)
		for (uint32 i = 0; i < 80; i++)
		{
			const uint32	e = Rom(kSide[w].table + i) & 0x3fff;
			const SOp		*&slot = kSupport[w][i];
			if (!e)
				slot = kSupToWait;
			else if (e == kSide[w].loop)
				slot = NULL;
			else if (!(slot = sPool.Find(e)))
			{
				SOp		ops[32];
				uint32	n;
				if (!WalkSupport(e, kSide[w].loop, kSide[w].bmap, kSide[w].bcnt, kSide[w].bpin, ops, n) ||
					!(slot = sPool.Put(e, ops, n, end)))
					return (false);
			}
		}
	return (true);
}

// ---- the mobility programs (data ROM $2F0 black, $340 white): "LD #off -> B; CALL step" and "LD #dir -> DR; CALL
// ray", each full or reduced by which routine it calls, up to the loop

Pool<MOp, 640>	moPool;

bool WalkMob (uint32 pc, bool white, MOp *ops, uint32 &n)
{
	for (n = 0; n < 15; n++, pc += 2)
	{
		if (IsJump(pc))
			return (Target(pc) == (white ? 0x0f32 : 0x0d5e));
		if (!IsCall(pc + 1))
			return (false);
		const uint32	h = Target(pc + 1);
		int8			op = 0;
		if (IsLd(pc, 2))
			op = (h == (white ? 0x0f3c : 0x0d68)) ? M_STEP : (h == (white ? 0x0f5b : 0x0d88)) ? M_STEPR : 0;
		else if (IsLd(pc, 6))
			op = (h == (white ? 0x0f67 : 0x0d94)) ? M_RAY : (h == (white ? 0x0f9d : 0x0dcc)) ? M_RAYR : 0;
		if (!op || !Arg(LdV(pc), ops[n].off))
			return (false);
		ops[n].op = op;
	}
	return (false);
}

bool BuildMob (void)
{
	static const MOp	end = { 0, 0 };
	moPool.Clear();
	for (uint32 w = 0; w < 2; w++)
		for (uint32 i = 0; i < 80; i++)
		{
			const uint32	e = Rom((w ? 0x340 : 0x2f0) + i) & 0x3fff;
			const MOp		*&slot = (w ? kMobWTable : kMobBTable)[i];
			if (!e)
				slot = kMobToWait;
			else if (!(slot = moPool.Find(e)))
			{
				MOp		ops[16];
				uint32	n;
				if (!WalkMob(e, w != 0, ops, n) || !(slot = moPool.Put(e, ops, n, end)))
					return (false);
			}
		}
	return (true);
}

// a CALL's target, or 0 for another instruction
inline uint32 CallTo (uint32 pc) { return (IsCall(pc) ? Target(pc) : 0); }

// ---- 301D's capture programs (data ROM $56E, pin mark / 2 + type), up to the loop at 3036: step and ray captures,
// the promoting ones with their bonus stored to $7CF first, and the king's where black doesn't attack

Pool<COp, 256>	coPool;

bool WalkCapture (uint32 pc, COp *ops, uint32 &n)
{
	for (n = 0; n < 15; n++)
	{
		if (IsJump(pc))
			return (Target(pc) == 0x3036);
		ops[n].bonus = 0;
		if (IsLd(pc, 4) && LdV(pc) == 0x7cf && IsLd(pc + 1, 15) && LdV(pc + 1) <= 0xff)
		{
			const uint32	h = CallTo(pc + 3);
			ops[n].bonus = (uint8) LdV(pc + 1);
			if (IsLd(pc + 2, 1) && h == 0x328f)
				ops[n].op = C_PROMO;
			else if (IsLd(pc + 2, 3) && h == 0x32b2)
				ops[n].op = C_RPROMO;
			else
				return (false);
			if (!Arg(LdV(pc + 2), ops[n].off))
				return (false);
			pc += 4;
		}
		else if (IsLd(pc, 1) && CallTo(pc + 1) == 0x3286)
		{
			ops[n].op = C_CAP;
			if (!Arg(LdV(pc), ops[n].off))
				return (false);
			pc += 2;
		}
		else if (IsLd(pc, 3) && CallTo(pc + 1) == 0x329c)
		{
			ops[n].op = C_RCAP;
			if (!Arg(LdV(pc), ops[n].off))
				return (false);
			pc += 2;
		}
		else if (IsLd(pc, 2) && LdV(pc) >= 0x100 && LdV(pc) < 0x140 && IsLd(pc + 6, 1) && CallTo(pc + 7) == 0x3286)
		{
			ops[n].op = C_KCAP;
			if (!Arg(LdV(pc + 6), ops[n].off) || LdV(pc) != (uint16) (0x121 + ops[n].off))
				return (false);
			pc += 8;
		}
		else
			return (false);
	}
	return (false);
}

bool BuildCapture (void)
{
	static const COp	end = { 0, 0, 0 };
	coPool.Clear();
	for (uint32 i = 0; i < 80; i++)
	{
		const uint32	e = Rom(0x56e + i) & 0x3fff;
		const COp		*&slot = kCapTable[i];
		if (!e)
			slot = kCapToWait;
		else if (e == 0x3036)
			slot = NULL;
		else if (!(slot = coPool.Find(e)))
		{
			COp		ops[16];
			uint32	n;
			if (!WalkCapture(e, ops, n) || !(slot = coPool.Put(e, ops, n, end)))
				return (false);
		}
	}
	return (true);
}

// ---- 33EC's black moves (data ROM $5BE, pin mark / 2 + type), up to the loop at 3411: steps and rays, the promoting
// ones with their bonus stored to $7CF first, and the king's where white doesn't attack

Pool<BOp, 256>	boPool;

bool WalkBlackMoves (uint32 pc, BOp *ops, uint32 &n)
{
	for (n = 0; n < 15; n++)
	{
		if (IsJump(pc))
			return (Target(pc) == 0x3411);
		ops[n].bonus = 0;
		if (IsLd(pc, 4) && LdV(pc) == 0x7cf && IsLd(pc + 1, 15) && LdV(pc + 1) <= 0xff)
		{
			ops[n].bonus = (uint8) LdV(pc + 1);
			if (IsLd(pc + 2, 1) && CallTo(pc + 3) == 0x3599)
			{
				ops[n].op = BM_PSTEP;
				if (!Arg(LdV(pc + 2), ops[n].off))
					return (false);
				pc += 4;
			}
			else if (IsLd(pc + 2, 4) && LdV(pc + 2) == 0x7d4 && IsLd(pc + 3, 15) && CallTo(pc + 4) == 0x35b0)
			{
				ops[n].op = BM_PRAY;
				if (!Arg(LdV(pc + 3), ops[n].off))
					return (false);
				pc += 5;
			}
			else
				return (false);
		}
		else if (IsLd(pc, 4) && LdV(pc) == 0x7d4 && IsLd(pc + 1, 15) && CallTo(pc + 2) == 0x35a0)
		{
			ops[n].op = BM_RAY;
			if (!Arg(LdV(pc + 1), ops[n].off))
				return (false);
			pc += 3;
		}
		else if (IsLd(pc, 2) && LdV(pc) >= 0x100 && LdV(pc) < 0x140 && IsLd(pc + 6, 1) && CallTo(pc + 12) == 0x3418)
		{
			ops[n].op = BM_KSTEP;
			if (!Arg(LdV(pc + 6), ops[n].off) || LdV(pc) != (uint16) (0x121 + ops[n].off))
				return (false);
			pc += 13;
		}
		else if (IsLd(pc, 1) && CallTo(pc + 6) == 0x3418)
		{
			ops[n].op = BM_STEP;
			if (!Arg(LdV(pc), ops[n].off))
				return (false);
			pc += 7;
		}
		else
			return (false);
	}
	return (false);
}

bool BuildBlackMoves (void)
{
	static const BOp	end = { 0, 0, 0 };
	boPool.Clear();
	for (uint32 i = 0; i < 80; i++)
	{
		const uint32	e = Rom(0x5be + i) & 0x3fff;
		const BOp		*&slot = kBMTable[i];
		if (!e)
			slot = kBMToWait;
		else if (e == 0x3411)
			slot = NULL;
		else if (!(slot = boPool.Find(e)))
		{
			BOp		ops[16];
			uint32	n;
			if (!WalkBlackMoves(e, ops, n) || !(slot = boPool.Put(e, ops, n, end)))
				return (false);
		}
	}
	return (true);
}

// ---- 37A4's unmarking programs (data ROM $60E, pin mark / 2 + type), up to an RT: the square A + off (CALL 385C),
// and rays through the pieces a data ROM table lets pass ("LD #dir -> TR; LD #tbl -> TRB; CALL 3861")

Pool<UOp, 256>	uPool;

bool WalkUnmark (uint32 pc, UOp *ops, uint32 &n)
{
	for (n = 0; n < 15; n++)
	{
		if (Ins(pc) == 0x400000)
			return (true);
		ops[n].tbl = 0;
		if (IsLd(pc, 2) && CallTo(pc + 1) == 0x385c)
		{
			ops[n].op = U_STEP;
			if (!Arg((uint16) (LdV(pc) - 0x5bc), ops[n].off))
				return (false);
			pc += 2;
		}
		else if (IsLd(pc, 3) && IsLd(pc + 1, 14) && CallTo(pc + 2) == 0x3861)
		{
			ops[n].op = U_RAY;
			if (!Arg(LdV(pc), ops[n].off))
				return (false);
			ops[n].tbl = LdV(pc + 1);
			pc += 3;
		}
		else
			return (false);
	}
	return (false);
}

bool BuildUnmark (void)
{
	static const UOp	end = { 0, 0, 0 };
	uPool.Clear();
	for (uint32 i = 0; i < 80; i++)
	{
		const uint32	e = Rom(0x60e + i) & 0x3fff;
		const UOp		*&slot = kUnTable[i];
		if (!e)
			slot = kUnToWait;
		else if (e == 0x385b)
			slot = NULL;
		else if (!(slot = uPool.Find(e)))
		{
			UOp		ops[16];
			uint32	n;
			if (!WalkUnmark(e, ops, n) || !(slot = uPool.Put(e, ops, n, end)))
				return (false);
		}
	}
	return (true);
}

// ---- 2000 (black) and 2692 (white): the threat programs (data ROM $4F4 / $504 by type) and the "new attacks"
// routines they call, which end at an RT

Pool<TOp, 1024, 192>	tPool;
Pool<HOp, 160>	hPool;

struct ThreatSide { uint32 table, loop, step, kstep, xch; };
const ThreatSide	kThreatSide[2] =
{
	{ 0x4f4, 0x2026, 0x20fa, 0x2103, 0x20f1 },
	{ 0x504, 0x26a6, 0x2772, 0x277b, 0x276a }
};

inline bool InMap (uint16 v) { return (v >= 0x500 && v < 0x600); }

// a called helper that marks A + off ('M') or the piece's own square ('F'); 0 for another
inline char ThreatHelper (uint32 h, int8 &off)
{
	if (!IsLd(h, 2) || !InMap(LdV(h)))
		return (0);
	off = (int8) (uint16) (LdV(h) - 0x5bc);
	return ((((Ins(h + 1) >> 4) & 15) == 1) ? 'M' : 'F');
}

// a "new attacks" routine: marks, rays, flags and marks behind an occupied square, following its jumps to the RT
bool WalkNewAttacks (uint32 pc, TOp *ops, uint32 &n)
{
	n = 0;
	for (uint32 guard = 0; guard < 64 && n < 31; guard++)
	{
		ops[n].arg = 0;
		if ((Ins(pc) >> 22) == 1)
			return (true);
		if (IsLd(pc, 6) && IsCall(pc + 1))
		{
			ops[n].op = T_RY;
			if (!Arg(LdV(pc), ops[n].off))
				return (false);
			n++, pc += 2;
			continue;
		}
		if (IsCall(pc))
		{
			const char	k = ThreatHelper(Target(pc), ops[n].off);
			if (!k)
				return (false);
			ops[n].op = (k == 'M') ? T_MK : T_SF;
			if (k == 'F')
				ops[n].off = 0;
			n++, pc += 1;
			continue;
		}
		if (IsLd(pc, 2) && (LdV(pc) < 0x100 || LdV(pc) >= 0xff00) && (Ins(pc + 4) >> 22) == 2)
		{
			int8	mk;
			if (Target(pc + 4) != pc + 6 || !IsCall(pc + 5) || ThreatHelper(Target(pc + 5), mk) != 'M')
				return (false);
			ops[n].op = T_IO;
			if (!Arg(LdV(pc), ops[n].off))
				return (false);
			ops[n].arg = mk;
			n++, pc += 6;
			continue;
		}
		if (IsLd(pc, 2) && InMap(LdV(pc)) && (IsLd(pc + 3, 15) || (IsLd(pc + 3, 2) && LdV(pc + 3) == 0x100)))
		{
			ops[n].op = T_TF;
			ops[n].off = (int8) (uint16) (LdV(pc) - 0x5bc);
			pc += IsLd(pc + 3, 15) ? 4 : 6;
			n++;
			continue;
		}
		if (IsJump(pc))
		{
			pc = Target(pc);
			continue;
		}
		return (false);
	}
	return (false);
}

const TOp *NewAttacks (uint32 pc)
{
	static const TOp	end = { 0, 0, 0 };
	const TOp			*p = tPool.Find(pc);
	if (p)
		return (p);
	TOp		ops[32];
	uint32	n;
	return (WalkNewAttacks(pc, ops, n) ? tPool.Put(pc, ops, n, end) : NULL);
}

bool WalkThreats (uint32 pc, const ThreatSide &t, HOp *ops, uint32 &n)
{
	for (n = 0; n < 15; n++)
	{
		HOp	&o = ops[n];
		o.empty = o.capture = NULL;
		o.off = 0;
		if (IsJump(pc) && Target(pc) == t.loop)
			return (true);
		if (IsLd(pc, 1) && IsLd(pc + 1, 8) && IsCall(pc + 2))
		{
			const uint32	h = Target(pc + 2);
			if (h != t.step && h != t.kstep)
				return (false);
			o.op = (h == t.step) ? H_STEP : H_KSTEP;
			if (!Arg(LdV(pc), o.off) || !(o.empty = NewAttacks(LdV(pc + 1) & 0x3fff)))
				return (false);
			pc += 3;
		}
		else if (IsLd(pc, 1) && LdV(pc) == 0x07cf)
		{
			// the 8 flag words round the piece, kept or put back
			o.op = IsLd(pc + 1, 2) ? H_SAVE : H_RESTORE;
			pc += 1 + 48;
		}
		else if ((Ins(pc) >> 22) == 0 && (Ins(pc) & 0xfff) == 0x001 && IsJump(pc + 1))
		{
			// TRB->A, then on to a ray: an exchange check and the empty squares' routine before it, the capture's after
			const uint32	x = Target(pc + 1);
			if (!IsCall(x - 3) || Target(x - 3) != t.xch || !IsCall(x - 1) || (Ins(x + 8) >> 22) != 2 ||
				Target(x + 8) != x + 12 || !IsCall(x + 9) || !IsCall(x + 11))
				return (false);
			o.op = H_BRAY;
			if (!Arg(LdV(x), o.off) || !(o.empty = NewAttacks(Target(x - 1))) || !(o.capture = NewAttacks(Target(x + 11))))
				return (false);
			pc = x + 12;
		}
		else if ((Ins(pc) >> 22) == 0 && (Ins(pc) & 0xfff) == 0x001)
		{
			// the lance's ray: its empty squares count for nothing
			const uint32	x = pc + 1;
			if ((Ins(x + 8) >> 22) != 2 || !IsCall(x + 11))
				return (false);
			o.op = H_LANCE;
			if (!Arg(LdV(x), o.off) || !(o.capture = NewAttacks(Target(x + 11))))
				return (false);
			pc = Target(x + 8);
		}
		else
			return (false);
	}
	return (false);
}

// ---- after each side's pieces, its drops: 7 blocks, each "LD #hand -> DP", its value to K, the first square to TRB,
// the call of its drop routine and the square to stop at to TR; its JZB goes to the next block

// a drop routine: rays "LD #dir -> DR; CALL" and inline marks into the drop map, to its RT
bool WalkDrop (uint32 pc, TOp *ops, uint32 &n)
{
	for (n = 0; n < 15; n++)
	{
		ops[n].arg = 0;
		if ((Ins(pc) >> 22) == 1)
			return (true);
		if (IsLd(pc, 6) && IsCall(pc + 1))
		{
			ops[n].op = T_RY;
			if (!Arg(LdV(pc), ops[n].off))
				return (false);
			pc += 2;
		}
		else if (IsLd(pc, 2) && InMap(LdV(pc)))
		{
			ops[n].op = T_MK;
			ops[n].off = (int8) (uint16) (LdV(pc) - 0x5bc);
			pc += IsLd(pc + 3, 15) ? 11 : 15;
		}
		else
			return (false);
	}
	return (false);
}

bool BuildDrops (uint32 w)
{
	static const TOp	end = { 0, 0, 0 };
	uint32				b = kThreatSide[w].loop;
	for (uint32 guard = 0; !IsLd(b, 4); b++)
		if (++guard > 16)
			return (false);
	for (uint32 i = 0; i < 7; i++)
	{
		if (!IsBranch(b + 3))
			return (false);
		const uint32	next = Target(b + 3);
		TDrop			&d = kThrDrops[w][i];
		uint32			call = 0, k = 0, trb = 0, tr = 0;
		for (uint32 q = b + 4; q < next; q++)
		{
			if (!k && IsLd(q, 10)) k = q;
			if (!trb && IsLd(q, 14)) trb = q;
			if (!call && IsCall(q)) call = q;
			if (call && !tr && IsLd(q, 3)) tr = q;
		}
		if (!k || !trb || !call || !tr)
			return (false);
		d.hand = LdV(b);
		d.value = LdV(k);
		d.first = LdV(trb);
		d.end = LdV(tr);
		const uint32	r = Target(call);
		if (!(d.ops = tPool.Find(r)))
		{
			TOp		ops[16];
			uint32	n;
			if (!WalkDrop(r, ops, n) || !(d.ops = tPool.Put(r, ops, n, end)))
				return (false);
		}
		b = next;
	}
	return (true);
}

bool BuildThreats (void)
{
	static const HOp	end = { 0, 0, NULL, NULL };
	tPool.Clear();
	hPool.Clear();
	for (uint32 w = 0; w < 2; w++)
	{
		const ThreatSide	&t = kThreatSide[w];
		for (uint32 i = 0; i < 16; i++)
		{
			const uint32	e = Rom(t.table + i) & 0x3fff;
			const HOp		*&slot = (w ? kHndW : kHndB)[i];
			if (!e)
				slot = kHndToWait;
			else if (!(slot = hPool.Find(e)))
			{
				HOp		ops[16];
				uint32	n;
				if (!WalkThreats(e, t, ops, n) || !(slot = hPool.Put(e, ops, n, end)))
					return (false);
			}
		}
		if (!BuildDrops(w))
			return (false);
	}
	return (true);
}

// ---- 1295: the kings' shelters, black's then white's: 8 blocks a side, each "LD #off -> B" first, its JS0B to the
// next block; the score table in the data ROM ($6xx) and the room's increment, its last LD to B

bool BuildShelters (void)
{
	uint32	b = 0x1295;
	for (uint32 w = 0; w < 2; w++)
	{
		uint32	guard = 0;
		while (!(IsLd(b, 2) && (int16) LdV(b) >= -11 && (int16) LdV(b) <= 11 && IsBranch(b + 4)))
			if (++b, ++guard > 32)
				return (false);
		for (uint32 i = 0; i < 8; i++)
		{
			const uint32	next = Target(b + 4);
			KBlock			&k = kShelter[w][i];
			if (next <= b || !IsLd(next - 3, 2) || LdV(next - 3) > 0xff || !Arg(LdV(b), k.d))
				return (false);
			k.tbl = 0;
			for (uint32 q = b; q < next && !k.tbl; q++)
				if (IsLd(q, 2) && LdV(q) >= 0x600 && LdV(q) < 0x700)
					k.tbl = LdV(q);
			k.inc = (uint8) LdV(next - 3);
			if (!k.tbl)
				return (false);
			b = next;
		}
	}
	return (true);
}

// Every table, from the dump; FALSE if its program isn't the one the native chip is written for.
bool BuildTables (const uint8 *image)
{
	image_prog = image;
	return (BuildGen() && BuildCap() && BuildBlock() && BuildHit() && BuildChk() &&
			BuildAttack() && BuildSupport() && BuildMob() && BuildCapture() && BuildBlackMoves() && BuildUnmark() &&
			BuildThreats() && BuildShelters());
}
