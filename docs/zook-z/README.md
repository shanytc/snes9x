# Zook Z (USA) (Unl) — Vast Fame protection support

Notes for the work that makes *Zook Z (USA) (Unl)* boot and play, and the
analysis scripts that produced (and check) the two tables the mapper carries.

The English release of *Zook Hero Z* is the only dump of the Vast Fame board
whose custom chip does the **bank switching** as well as the usual anti-copy
challenge. hhugboy's `MbcUnlVf001` implements the older Taiwanese protocol
(`$7000=$96` config mode, rotate-XOR); it does not cover this board, so no
emulator ran this cart before.

Detected by the header title `ZOCK2000` (`Cart::vf_zook`), on top of the
existing `MbcType::Vf001` logo detection.

Status: boots and plays; both bugs below are fixed and confirmed in extended
play. The chip is emulated, not patched — the ROM image is untouched.

## What the chip does

Two mechanisms, both on the `$7xxx`/`$Axxx` ports. Only the address bits that
survive `addr & 0xF0FF` matter, so `$7080`/`$7180`/`$7480`… are one port and
`$A080`/`$A180`/`$A380`… are another.

### 1. Bank switching — `$7081`

`RST $20` (`JP $3EEE`) sends **four bytes** taken from the inline operand after
the `E7`, then reads `$7FFF` (every bank's last byte is its own number) and
caches it in `$D300`. `RST $30` does the same for a table entry. Only the
**first three bytes** select the bank; the fourth varies between sites that
select the same bank.

Nothing resets the four-byte shift register — see the interrupt race below.

The game also switches banks the plain MBC5 way (`RST $28` → `$2000`), which
needs no special handling.

### 2. Challenge / reply — `$7x80` → `$Ax80`

The game writes a byte sequence to `$7x80`, reads the answer at `$Ax80`, and
either compares it (`cp nn`) or uses it directly as data — an LCDC value, a
state index, a jump address, a counter. A wrong answer parks the game in a
deliberate halt (`jp $147B`).

Sequences are built two ways: inline `LD (HL),imm` runs, or a copy loop that
sends a table of bytes. Several "tables" are the game's own **code bytes**,
which is a neat way to make the key double as something that must not change.

Buffer rule the mapper implements: a read closes the sequence, and the `$31`
written immediately after a read is the terminator and is swallowed. A second
read inside the same `DI` block therefore keys on just the bytes written
between the two reads. Every challenge site brackets itself with `DI`/`EI`.

## How the tables were derived

There is no formula. Ruled out on the real data: affine maps over GF(2), byte
sums, CRC8 (all polynomials/inits), rotate/xor/add/multiply running hashes,
LFSRs, bit permutations, and pairwise byte combinations — for both the bank
codes and the replies.

The oracle is **Luke Yingxiong Z (Taiwan) (Unl)**, the same game built without
the chip. Its `RST $20` is a plain `LD ($D300),A / LD ($2000),A`, so where the
USA build sends a code the twin loads a constant.

* **Replies** (64 entries) — from the site's own `cp nn` where it has one,
  otherwise from the constant the twin stores into the same consumer, with any
  arithmetic between the read and the consumer inverted.
* **Bank codes** (206 entries) — from `RST 20` sites paired with the twin, and
  from every `RST 30` jump-table entry. Table entries pair by index and are
  confirmed by the address fields, which are byte-identical in both builds.

Both tables were regenerated from scratch by an independent pipeline and
compared against what shipped: the reply table matched on all 64 entries.

## Is there a config phase? No.

The older Vast Fame chip (taizou's `MbcUnlVf001`) is *programmed* first:
`$7000=$96` opens config mode, `$700F=$96` closes it, and writes in between load
a rotate-XOR running value that keys everything after. If this board had an
equivalent, the codes and replies would be computable from it. It does not:

* The only ports the game ever writes are `$7081`/`$7181` (bank codes) and
  `$7080`/`$7180`/`$7480`/`$7580`/`$7A80`/`$7B80`/`$7F80` (challenges). No other
  address in `$6000-$7FFF` is ever a write target.
* `$96` appears four times in the ROM and none is a config write: two are bytes
  *inside* challenge sequences (`77 45 03 96` at `00:0267`, `20 96` at
  `00:0BDA`), the other two write WRAM in banks `3B`/`3C`.
* Nothing writes a `$7x00` / `$7x0F` register at all.

So the chip is used cold, and its mapping is a **fixed, unkeyed function**. That
is worth knowing: a closed form should therefore exist in principle, and its
absence across everything tried above suggests the part is a lookup in silicon
(ROM/PLA) rather than an arithmetic scramble. Recovering it from the ROM alone
would need either more samples than the twin can give, or the hardware.

## Bug 1 — level entry hung or bounced to the title

Three causes, all in the bank table:

1. **`7E 83 80` mapped to bank `1B`, should be `05`.** The block aligner paired
   the USA switch with the *previous* switch in the twin, which had two in the
   same block. The twin reads `LD A,$1B / RST20 / CALL $4023 … LD A,$05 /
   RST20 / CALL $5B64`; the USA site is the one before `CALL $5B64`.
2. **43 codes missing** because the original extraction only read the first few
   entries of each `RST 30` table. The level path uses entry 10 (bank `1D`).
3. **15 more missing** from the stride-4 table at `$1676`, and 15 from `$2148`
   (the USA build duplicates the twin's single stage→bank table at `$13ED`,
   with different codes at each site).

The fix for (1) was to stop trusting block alignment and re-derive every code
with an **anchor**: USA `RST20 <code> CALL nnnn` must pair with twin
`LD A,bb / RST20 / CALL nnnn` for the same `nnnn` (`verify.py`), and for sites
without a call, with the following instruction stream, masking operands that
point into bank 0 because that bank moved between builds (`verify3.py`).

An unknown code now leaves the bank unchanged rather than switching wrongly.

## Bug 2 — an interrupt race (crashes at random points)

Symptom: the game ran, then corrupted graphics or died at unpredictable points.

The cause was mine, not the cart's. I had made the `$7FFF` bank-marker read
reset the code shift register, reasoning that it ends a transfer. But `RST $20`
and `RST $30` run with **interrupts enabled**, and the VBlank handler at `$3EA4`
reads `$7FFF` itself. An interrupt landing between the four code bytes therefore
reset the register mid-transfer, and the leftover bytes plus the next transfer's
bytes formed a garbage code — timing-dependent, so it struck at random points.
The stray "RAM-built" codes seen earlier (`C3 00 D2 4D`, `C0 00 D2 4C`) were the
same artifact, which is why they varied per run and matched nothing in the ROM.

The chip has to be a plain four-byte shift register that commits every four
writes: that is the only behaviour consistent with transfers running under
interrupts. The reset and its guard flag are gone.

## Verification

* Bank codes, three independent passes against the twin: 62 call-anchored
  (1 wrong, fixed), 59 stream-anchored, and every jump-table entry confirmed by
  address fields. No disagreements remain.
* Reply table regenerated from scratch: all 64 entries matched.
* Four 12000-frame scripted sessions across boot policies 1 (GBC), 4 (SGB2) and
  7 (auto), through several stages: no hang, no unknown code.
* Four other Vast Fame carts (Digimon 7 / 3 Crystal / Adventure 2001 / Pocket)
  still boot — the new path is gated on `vf_zook`.
* Confirmed by hand in the app: the level-entry hang and the random mid-game
  crashes are both gone.

## Code

| File | Change |
| --- | --- |
| `sgb/gb_mbc.cpp` | `kVfzBankCodes` (206), `kVfzReplies` (64), the `$7081` code register, the `$7x80` sequence recorder, the `$Ax80` reply hook |
| `sgb/gb_mbc.h` | `vfz_*` fields appended to `MbcUnl`, with `vf_pad` keeping the old blob size |
| `sgb/sgb.cpp` | savestate version 9; v7/v8 blobs load at `offsetof(MbcUnl, vfz_on)` |
| `sgb/gb_cart.{h,cpp}` | `Cart::vf_zook`, set from the `ZOCK2000` title |

`VFZ_TRACE=1` prints unknown codes and sequences, `=2` adds every applied bank
and matched reply, `=3` logs each byte written to the code port.

## Tooling

| Script | Purpose |
| --- | --- |
| `final2.py` | regenerates the reply table (replays the mapper's buffer rule) |
| `verify.py` | checks bank codes against the twin via the call target |
| `verify3.py` | same, anchored on the following instruction stream |
| `audit.py` | reports which codes are confirmed, and by which method |
| `tables2.py` | pairs `RST 30` jump-table entries with the twin |
| `galign.py` | bank-0 instruction alignment between the two builds |
| `sites2.py` / `gold2.py` | per-site extraction of sequence, arithmetic and consumer |

Each script expects both ROMs in the working directory, named
`Zook Z (USA) (Unl).gbc` and `Luke Yingxiong Z (Taiwan) (Unl).gbc`, and reads the
current tables straight out of `sgb/gb_mbc.cpp` to diff against. `bank_table.c`
and `reply_table.c` are the generated tables as pasted into that file.

Harness note: `sgbcprobe` gained `PRESS=frame:btn:len,...` (buttons `SABTUDLR`)
for scripted input, and unbuffered stdout so core traces interleave with frames.

## If something else breaks

Run with `VFZ_TRACE=1`. An unknown code or sequence names the exact bytes; find
the site, align it with the Taiwanese twin, and read the constant it uses.
Never guess a value — a wrong-but-plausible bank fails silently, which is what
made bug 1 hard to see.
