/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

// The memory module: named regions ("domains", memdomains.cpp) read and
// written without the side effects or bus timing a CPU access would have, plus
// memory hooks.

#include <cstring>

#include "lua/lua_internal.h"
#include "memdomains.h"
#include "memmap.h"
#include "ppu.h"
#include "apu/apu.h"
#include "sgb/sgb.h"

namespace
{

typedef S9xMemDomain Domain;

bool GameBoyMode (void)
{
	return S9xMemGameBoyMode();
}

// The current system's domains.
const Domain *Domains (int *count)
{
	return S9xMemDomains(GameBoyMode() ? S9X_MEM_GB : S9X_MEM_SNES, count);
}

// The SNES bus, the one domain that wraps (at 24 bits); it is the table's first.
bool IsSNESBus (const Domain *d)
{
	int	count = 0;
	return d == S9xMemDomains(S9X_MEM_SNES, &count);
}

const char	*all_domain_names[] = { "bus", "wram", "sram", "rom", "vram", "oam", "cgram", "aram", "hram" };

const Domain *FindDomain (const char *name)
{
	int	count = 0;
	const Domain	*domains = Domains(&count);
	for (int i = 0; i < count; i++)
		if (!strcmp(domains[i].name, name))
			return &domains[i];
	return nullptr;
}

// The domain comes from the closure of memory.<domain>.fn, else from the
// optional argument at `arg` (default "bus").
const Domain *CheckDomain (lua_State *L, int arg)
{
	const char	*name = lua_type(L, lua_upvalueindex(1)) == LUA_TSTRING
	                    ? lua_tostring(L, lua_upvalueindex(1))
	                    : luaL_optstring(L, arg, "bus");
	LuaRequireGame(L);
	const Domain	*d = FindDomain(name);
	if (!d)
	{
		bool	known = false;
		for (const char *n : all_domain_names)
			known = known || !strcmp(n, name);
		if (known)
			luaL_error(L, "memory domain '%s' isn't available for %s", name, GameBoyMode() ? "a Game Boy game" : "a SNES game");
		luaL_error(L, "no memory domain named '%s'", name);
	}
	return d;
}

uint32 CheckRange (lua_State *L, int arg, const Domain *d, lua_Integer count)
{
	lua_Integer	address = luaL_checkinteger(L, arg);
	lua_Integer	size = d->size();
	if (IsSNESBus(d))
	{
		// The bus wraps, but one call never reads more than all of it.
		if (count > size)
			luaL_error(L, "%I bytes is more than the whole bus (0x1000000 bytes)", count);
		return (uint32) (address & 0xffffff);
	}
	// Written so a huge address or count can't overflow past the check.
	if (address < 0 || count < 0 || count > size || address > size - count)
	{
		char	text[160];
		snprintf(text, sizeof(text), "address 0x%llX is outside '%s' (0x%X bytes)",
		         (unsigned long long) address, d->name, (unsigned) size);
		luaL_error(L, "%s", text);
	}
	return (uint32) address;
}

uint32 Next (const Domain *d, uint32 address, int i)
{
	return IsSNESBus(d) ? (address + i) & 0xffffff : address + i;
}

template <int bytes, bool is_signed, bool big_endian>
int mem_read (lua_State *L)
{
	const Domain	*d = CheckDomain(L, 2);
	uint32	address = CheckRange(L, 1, d, bytes);
	uint32	value = 0;
	for (int i = 0; i < bytes; i++)
	{
		int	shift = big_endian ? (bytes - 1 - i) * 8 : i * 8;
		value |= (uint32) d->read(Next(d, address, i)) << shift;
	}

	lua_Integer	result = value;
	if (is_signed && (value & (1u << (bytes * 8 - 1))))
		result -= (lua_Integer) 1 << (bytes * 8);
	lua_pushinteger(L, result);
	return 1;
}

void RequireWritable (lua_State *L, const Domain *d)
{
	if (!d->write)
		luaL_error(L, "memory domain '%s' is read-only", d->name);
}

template <int bytes, bool big_endian>
int mem_write (lua_State *L)
{
	const Domain	*d = CheckDomain(L, 3);
	RequireWritable(L, d);
	uint32	address = CheckRange(L, 1, d, bytes);
	uint32	value = (uint32) luaL_checkinteger(L, 2);
	for (int i = 0; i < bytes; i++)
	{
		int	shift = big_endian ? (bytes - 1 - i) * 8 : i * 8;
		d->write(Next(d, address, i), (uint8) (value >> shift));
	}
	return 0;
}

int mem_read_bytes (lua_State *L)
{
	const Domain	*d = CheckDomain(L, 3);
	lua_Integer	count = luaL_checkinteger(L, 2);
	uint32	address = CheckRange(L, 1, d, count);
	lua_createtable(L, (int) std::max<lua_Integer>(count, 0), 0);
	for (lua_Integer i = 0; i < count; i++)
	{
		lua_pushinteger(L, d->read(Next(d, address, (int) i)));
		lua_rawseti(L, -2, i + 1);
	}
	return 1;
}

int mem_read_string (lua_State *L)
{
	const Domain	*d = CheckDomain(L, 3);
	lua_Integer	count = luaL_checkinteger(L, 2);
	uint32	address = CheckRange(L, 1, d, count);
	luaL_Buffer	b;
	luaL_buffinit(L, &b);
	for (lua_Integer i = 0; i < count; i++)
		luaL_addchar(&b, (char) d->read(Next(d, address, (int) i)));
	luaL_pushresult(&b);
	return 1;
}

int mem_write_bytes (lua_State *L)
{
	const Domain	*d = CheckDomain(L, 3);
	RequireWritable(L, d);

	if (lua_type(L, 2) == LUA_TSTRING)
	{
		size_t		length;
		const char	*data = lua_tolstring(L, 2, &length);
		uint32		address = CheckRange(L, 1, d, (lua_Integer) length);
		for (size_t i = 0; i < length; i++)
			d->write(Next(d, address, (int) i), (uint8) data[i]);
		return 0;
	}

	luaL_checktype(L, 2, LUA_TTABLE);
	lua_Integer	length = luaL_len(L, 2);
	uint32		address = CheckRange(L, 1, d, length);
	for (lua_Integer i = 0; i < length; i++)
	{
		lua_geti(L, 2, i + 1);
		d->write(Next(d, address, (int) i), (uint8) luaL_checkinteger(L, -1));
		lua_pop(L, 1);
	}
	return 0;
}

int mem_size (lua_State *L)
{
	lua_pushinteger(L, CheckDomain(L, 1)->size());
	return 1;
}

int mem_domains (lua_State *L)
{
	lua_newtable(L);
	if (!LuaGameLoaded())
		return 1;

	int	n = 0, count = 0;
	const Domain	*domains = Domains(&count);
	for (int i = 0; i < count; i++)
		if (domains[i].size())
		{
			lua_pushstring(L, domains[i].name);
			lua_rawseti(L, -2, ++n);
		}
	return 1;
}

// Hooks take a bus address, or {first, last}; memory.wram.* takes WRAM offsets.
template <int kind>
int mem_on (lua_State *L)
{
	bool	wram = lua_type(L, lua_upvalueindex(1)) == LUA_TSTRING &&
	               !strcmp(lua_tostring(L, lua_upvalueindex(1)), "wram");
	if (lua_type(L, lua_upvalueindex(1)) == LUA_TSTRING && !wram &&
	    strcmp(lua_tostring(L, lua_upvalueindex(1)), "bus"))
		luaL_error(L, "memory hooks watch the bus or WRAM; use memory.on_* or memory.wram.on_*");
	if (GameBoyMode())
		luaL_error(L, "memory hooks aren't available for Game Boy games yet");

	lua_Integer	first, last;
	if (lua_istable(L, 1))
	{
		lua_geti(L, 1, 1);
		lua_geti(L, 1, 2);
		first = luaL_checkinteger(L, -2);
		last = luaL_checkinteger(L, -1);
		lua_pop(L, 2);
	}
	else
		first = last = luaL_checkinteger(L, 1);

	if (wram)
	{
		if (first < 0 || last > 0x1ffff || first > last)
			luaL_argerror(L, 1, "WRAM offsets run from 0 to 0x1FFFF");
		first += 0x7e0000;
		last += 0x7e0000;
	}

	if (first > last || last > 0xffffff || first < 0)
		luaL_argerror(L, 1, "expected an address or a {first, last} range on the 24-bit bus");

	// Fold a mirror range ($00:0100 is $7E:0100) when it folds in one piece.
	uint32	a = LuaNormalizeBus((uint32) first), b = LuaNormalizeBus((uint32) last);
	if (b >= a && b - a == (uint32) (last - first))
		return LuaAddCallback(L, kind, 2, a, b);
	return LuaAddCallback(L, kind, 2, (uint32) first, (uint32) last);
}

const luaL_Reg	access_functions[] =
{
	{ "read_u8",		mem_read<1, false, false> },
	{ "read_s8",		mem_read<1, true, false> },
	{ "read_u16",		mem_read<2, false, false> },
	{ "read_s16",		mem_read<2, true, false> },
	{ "read_u24",		mem_read<3, false, false> },
	{ "read_s24",		mem_read<3, true, false> },
	{ "read_u32",		mem_read<4, false, false> },
	{ "read_s32",		mem_read<4, true, false> },
	{ "read_u16_be",	mem_read<2, false, true> },
	{ "read_s16_be",	mem_read<2, true, true> },
	{ "read_u24_be",	mem_read<3, false, true> },
	{ "read_u32_be",	mem_read<4, false, true> },
	{ "read_s32_be",	mem_read<4, true, true> },
	{ "write_u8",		mem_write<1, false> },
	{ "write_u16",		mem_write<2, false> },
	{ "write_u24",		mem_write<3, false> },
	{ "write_u32",		mem_write<4, false> },
	{ "write_u16_be",	mem_write<2, true> },
	{ "write_u24_be",	mem_write<3, true> },
	{ "write_u32_be",	mem_write<4, true> },
	{ "read_bytes",		mem_read_bytes },
	{ "read_string",	mem_read_string },
	{ "write_bytes",	mem_write_bytes },
	{ "size",			mem_size },
	{ "on_read",		mem_on<LUA_CB_READ> },
	{ "on_write",		mem_on<LUA_CB_WRITE> },
	{ "on_exec",		mem_on<LUA_CB_EXEC> },
	{ nullptr, nullptr }
};

// memory.wram etc.: the same functions with the domain bound.
void PushDomainTable (lua_State *L, const char *name)
{
	lua_createtable(L, 0, (int) (sizeof(access_functions) / sizeof(access_functions[0])));
	for (const luaL_Reg *r = access_functions; r->name; r++)
	{
		lua_pushstring(L, name);
		lua_pushcclosure(L, r->func, 1);
		lua_setfield(L, -2, r->name);
	}
	lua_pushstring(L, name);
	lua_setfield(L, -2, "name");
}

int mem_domain (lua_State *L)
{
	const char	*name = luaL_checkstring(L, 1);
	lua_getglobal(L, "memory");
	lua_getfield(L, -1, name);
	if (!lua_istable(L, -1))
		luaL_error(L, "no memory domain named '%s'", name);
	return 1;
}

}	// namespace

void LuaOpenMemory (lua_State *L)
{
	luaL_newlib(L, access_functions);

	lua_pushcfunction(L, mem_domains);
	lua_setfield(L, -2, "domains");
	lua_pushcfunction(L, mem_domain);
	lua_setfield(L, -2, "domain");

	for (const char *name : all_domain_names)
	{
		PushDomainTable(L, name);
		lua_setfield(L, -2, name);
	}

	lua_setglobal(L, "memory");
}
