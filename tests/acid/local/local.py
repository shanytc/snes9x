"""Our additions to the shootout's suites, merged by make_manifest.py.

acid/defs/ stays a verbatim copy of upstream; anything we add lives here.

EXTRA     - tests appended after the upstream ones, as manifest fields.
REVISIONS - per-CGB-revision expectations, test name -> {revision: expect}.
            revision is "C", "D" or "E" (CPU CGB C/D/E). expect is a reference
            picture (relative to baseline/default/), "hwfail" (that chip fails
            the test as well) or "none" (no reference for that chip). A
            revision not listed keeps the test's normal expectation.
"""

import os

_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
_MEALY = "mealybug-tearoom-tests/ppu/"

EXTRA = []
REVISIONS = {}

# Mealybug PPU tests on a Game Boy Color: the suite ships reference pictures
# for CPU CGB C and CPU CGB D (none for E), so E runs them for information.
for _rom in sorted(os.listdir(os.path.join(_ROOT, "tests", _MEALY))):
    if not _rom.endswith(".gb"):
        continue
    _base = _rom[:-3]
    _revs = {}
    for _r in ("C", "D"):
        _img = _MEALY + "%s_cgb_%s.png" % (_base, _r.lower())
        if os.path.exists(os.path.join(_ROOT, "baseline", "default", _img)):
            _revs[_r] = _img
    if not _revs:
        continue
    _name = _MEALY + _rom + " (CGB)"
    EXTRA.append((_name, "CGB", 0.5, _MEALY + _rom, [], []))
    REVISIONS[_name] = _revs

# SameSuite's APU notes (apu/README.md): CPU CGB E passes every test; CPU CGB D
# all but channel_1_sweep_restart_2; CPU CGB C passes the channel 3 and
# non-channel tests while "most" of the rest fail, without saying which - so
# channels 1, 2 and 4 have no reference on C.
REVISIONS["samesuite/apu/channel_1/channel_1_sweep_restart_2.gb"] = {"D": "hwfail"}
for _ch in (1, 2, 4):
    REVISIONS["samesuite/apu/channel_%d/*" % _ch] = {"C": "none"}
