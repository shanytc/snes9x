/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#ifndef _SGB_GB_KNOB_H_
#define _SGB_GB_KNOB_H_

#include <cstdlib>
#include <cstring>

namespace SGB {

// Reads an ACID_* timing override once, for the accuracy knobs the GB core
// is tuned with. Always call it through a function-local
//
//     static const int x = AcidKnob("ACID_X", default);
//
// so C++ guarantees a single, thread-safe initialisation. The older form
//
//     static int x = -1;
//     if (x < 0) { x = getenv(...); y = getenv(...); }
//
// was wrong on two counts once several cores ran tests at the same time: a
// second core could see the guard already written while the rest of the
// block was still filling in, and it read back a sentinel; and a knob whose
// default was itself negative never stopped satisfying its own guard, so it
// called getenv on every single call.
// The tuned timing: the values Gambatte's hwtests and the acid suites pass
// with. A knob not listed keeps its call-site default.
struct AcidDefault { const char *name; int value; };
inline const AcidDefault kAcidDefaults[] = {
	{ "ACID_RDC", 2 }, { "ACID_L0C", 1 }, { "ACID_LEADC", 3 }, { "ACID_VLYC", 4 }, { "ACID_V3C", 4 },
	{ "ACID_MSKC", 2 }, { "ACID_M1C", 8 }, { "ACID_CMP1C", 6 }, { "ACID_CMP2C", 2 },
	{ "ACID_LYKC", 4 }, { "ACID_LYG", 1 }, { "ACID_L153C", 2 }, { "ACID_Z0C", 1 }, { "ACID_C0C", 1 },
	{ "ACID_M3XL", 4 }, { "ACID_D2C", 6 }, { "ACID_DLC", 8 }, { "ACID_DVC", 7 }, { "ACID_VBC", 6 },
	{ "ACID_D0C", 1 }, { "ACID_VPC", 11 }, { "ACID_D0L", 4 }, { "ACID_LEADC_DS", 3 },
	{ "ACID_V3C_DS", 4 }, { "ACID_MSKC_DS", 2 }, { "ACID_M1C_DS", 8 }, { "ACID_CMP1C_DS", 7 },
	{ "ACID_CMP2C_DS", 1 }, { "ACID_LYKC_DS", 5 }, { "ACID_Z0C_DS", 0 }, { "ACID_VLYC_DS", 4 },
	{ "ACID_M3XC_DS", 1 }, { "ACID_DSA", -2 }, { "ACID_STP_UP", 2 }, { "ACID_STL_UP", 32767 },
	{ "ACID_STL_DN", 32769 }, { "ACID_LWPC_DS", 3 }, { "ACID_D2C_DS", 5 }, { "ACID_DLC_DS", 7 },
	{ "ACID_D0C_DS", 1 }, { "ACID_DVC_DS", 12 }, { "ACID_VBC_DS", 8 }, { "ACID_VPC_DS", 11 },
	{ "ACID_L153C_DS", 3 }, { "ACID_DL0C_DS", 8 }, { "ACID_WYA_DS", 0 }, { "ACID_WYB_DS", 4 },
	{ "ACID_WY0_DS", 8 }, { "ACID_WSC", 2 }, { "ACID_WSC_DS", 5 }, { "ACID_CGBACC", 1 },
	{ "ACID_CPPH", 0 }, { "ACID_HWC", 1 }, { "ACID_TSG", 0 }, { "ACID_WSL", 3 }, { "ACID_WSL_DS", 4 },
	{ "ACID_IRQV", 1 }, { "ACID_IV2_DS", 2 }, { "ACID_IVL_DS", 8 }, { "ACID_IV1", 4 },
	{ "ACID_IV1_DS", 4 }, { "ACID_IVWS_DS", 1 }, { "ACID_IVWL_DS", 4 }, { "ACID_IV2W", 4 },
	{ "ACID_IFW", 2 }, { "ACID_TMC", 127 }, { "ACID_STDIV", 1 }, { "ACID_STDL", 4 },
	{ "ACID_SSD_DN", 1 }, { "ACID_HDMAX", 1 }, { "ACID_DMAOVH_DS", 4 }, { "ACID_WTE", 0 },
	{ "ACID_WTX", 1 }, { "ACID_WYG", 1 }, { "ACID_WY2", 2 }, { "ACID_WYB", 5 }, { "ACID_WY0", 9 },
	{ "ACID_IV0E_DS", 2 }, { "ACID_DSX", 1 }, { "ACID_WTS", 0 }, { "ACID_YLATCH", 0 },
	{ "ACID_SCYC", 4 }, { "ACID_SCYC_DS", 6 }, { "ACID_PBS", 1 }, { "ACID_SCFAST", 1 },
	{ "ACID_SERDIV", 1 }, { "ACID_SER256", 1 }, { "ACID_IVLG", 1 }, { "ACID_IVWLD", 2 },
	{ "ACID_IVWLD_DS", 1 }, { "ACID_SZX", 1 }, { "ACID_SZB", 7 }, { "ACID_SZB_DS", 8 },
	{ "ACID_HALTP", 1 }, { "ACID_UHDROP", 1 }, { "ACID_HDBUSY", 33 }, { "ACID_DMAHALT", 1 },
	{ "ACID_IDP", 1 }, { "ACID_IDT", 1 }, { "ACID_IDW_DS", 2 }, { "ACID_DIVS", 40 },
	{ "ACID_PBA", 1 }, { "ACID_DIVS_C", 4 }, { "ACID_WLD", 1 }, { "ACID_WLDE_DS", 1 },
	{ "ACID_APUDN", 1 }, { "ACID_APUPAR", 1 }, { "ACID_ADVP", 4 }, { "ACID_PONK", 4 },
	{ "ACID_DUTL", 1 }, { "ACID_ACCLC", 4 }, { "ACID_ACCLV", 4 }, { "ACID_ACCLVW", 4 },
	{ "ACID_ACCLV_DS", 2 }, { "ACID_WYON", 1 }, { "ACID_STATEV", 1 }, { "ACID_SEV_LCON", 2 },
	{ "ACID_IFWD", 1 }, { "ACID_WCY", 1 }, { "ACID_SEV_MX", 159 }, { "ACID_SEV_MK", 2 },
	{ "ACID_L0NS", 1 }, { "ACID_OBJAB", 1 }, { "ACID_OBJAE", 2 }, { "ACID_L0SX", 9 },
	{ "ACID_L0SX_DS", 8 }, { "ACID_SCXC", 4 }, { "ACID_IDS", 1 }, { "ACID_IDWV_DS", 1 },
	{ "ACID_WYWE", 3 }, { "ACID_WYWE_DS", 3 }, { "ACID_WYPC_DS", 3 }, { "ACID_WY2_DS", 0 },
	{ "ACID_SCXPRE_DS", 1 }, { "ACID_WLDS_DS", 6 }, { "ACID_WEUP", 2 }, { "ACID_WEUP_DS", 0 },
	{ "ACID_SZBU", 8 }, { "ACID_SZBU_DS", -1 }, { "ACID_SWLA", 8 }, { "ACID_SWLA_D", 4 },
	{ "ACID_ENVLA", 4 }, { "ACID_ENVLA_D", 4 }, { "ACID_DSTWRAP", 1 }, { "ACID_STDG", 1 },
	{ "ACID_ADVSW", 4 }, { "ACID_STRQ", 1 }, { "ACID_ACCLOE_DS", 80 }, { "ACID_DMGX", 1 },
	{ "ACID_RDC_D", 2 }, { "ACID_TMC_D", 127 }, { "ACID_HWC_D", 2 }, { "ACID_WSC_D", 1 },
	{ "ACID_WXC_D", 1 }, { "ACID_WTE_D", 0 }, { "ACID_WTX_D", 0 }, { "ACID_DMGACC", 1 },
	{ "ACID_ACCL_D", 1 }, { "ACID_IVSG_D", 1 }, { "ACID_IVWS_D", 0 }, { "ACID_WTS_D", 0 },
	{ "ACID_WY2_D", 0 }, { "ACID_DSX_D", 2 }, { "ACID_IVWL_D", 2 }, { "ACID_IV20_D", 5 },
	{ "ACID_IV2W_D", 2 }, { "ACID_IVWLD_D", 0 }, { "ACID_SZB_D", 7 }, { "ACID_IDT_D", 0 },
	{ "ACID_WYA_D", 1 }, { "ACID_WY0_D", 8 }, { "ACID_WLD_D", 1 }, { "ACID_WLDE_D", 1 },
	{ "ACID_L0SX_D", 8 }, { "ACID_WYWE_D", 0 }, { "ACID_WCE_D", 1 }, { "ACID_HALTW_D", 5 },
	{ "ACID_OMDISC_D", 1 },
};

// An ACID_* environment variable still overrides the built-in value.
inline int AcidKnob(const char *name, int def)
{
	if (const char *e = getenv(name))
		return atoi(e);
	for (const AcidDefault &d : kAcidDefaults)
		if (strcmp(d.name, name) == 0)
			return d.value;
	return def;
}

// A knob whose built-in value depends on the chip revision: std for the
// default units, alt for CPU CGB C / DMG-CPU-08. An ACID_* env value wins
// for both, so the test configs keep working.
struct RevKnob
{
	int std_v, alt_v;
	RevKnob(const char *name, int std_def, int alt_def)
	{
		const char *e = getenv(name);
		std_v = e ? atoi(e) : AcidKnob(name, std_def);
		alt_v = e ? atoi(e) : alt_def;
	}
	int at(bool alt) const { return alt ? alt_v : std_v; }
};

} // namespace SGB

#endif
