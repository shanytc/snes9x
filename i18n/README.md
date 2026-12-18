# Snes9x translations (shared `i18n/` folder)

This folder holds the translation catalog shared by **all** Snes9x front-ends
(win32, Qt and GTK). Each `<lang>.po` pairs an English source string
(`msgid`) with its translation (`msgstr`); `snes9x.pot` is the template listing
every translatable string. English is never stored here — it is the built-in
baseline, so a missing/empty translation simply falls back to English.

## One entry per string
Every front-end reads `<lang>.po` at runtime through `common/i18n_catalog`, and
finds a string by the same key, so one entry serves win32, Qt and GTK:
* The key drops mnemonics (`&File`, GTK's `_File`), a trailing ellipsis and a
  tab accelerator: the catalog holds `File`, `Open ROM`. Translations follow
  suit (no `&`/`_`/`(_F)`, no trailing `…`); each front-end puts back the
  source's ellipsis, accelerator and outer spaces.
* A string with no exact entry uses one that differs only in case past the
  first letter (`Show frame rate` / `Show Frame Rate`; ALL CAPS stays apart), a
  trailing colon (`Tilt Up` / `Tilt Up:`) or the placeholder style (`%1`, `%s`,
  `{}`): the colon and placeholders are fitted to the source.
`i18n/extract_strings.py` mirrors that rule (`normalize_key`, `fold_key`): keep
the two in step.

## How the win32 build uses these
The win32 build reads `<lang>.po` directly at runtime from an `i18n/` folder
placed next to `snes9x.exe`. The on-disk `.po` files are also what drives the
**Translations** menu: each `<lang>.po` present adds its language. Delete them and
the app runs in English. No rebuild is needed to add or edit a translation.

Dialogs call `LocalizeDialog(hDlg)` from `WM_INITDIALOG`, which localizes twice:
once immediately, and once more after the handler returned (before the first
paint), so a dialog that overwrites its `.rc` text with a hardcoded English
`SetDlgItemText`/`SetWindowText` default still ends up translated. Text written
to a control *after* init — tab switches, status lines — is not covered; wrap
those in `_L(...)` at the call site.

## How the Qt and GTK builds use these
Both read `<lang>.po` from the source tree's `i18n/` when run from their build
folder, and from `<prefix>/share/snes9x/i18n` once installed (the AppImage
too); each `<lang>.po` present adds its language to File > Language. GTK's
`_()`, `ngettext()` and `snes9x.ui` go through the same catalog (`gtk_i18n.h`),
not a gettext `.mo`; GTK's own stock strings still come from the system's GTK
translations.

## Updating the string template
Run the unified extractor to pull win32, Qt and GTK strings into the catalog. It appends any new string to `snes9x.pot`, then gives every `<lang>.po` each `snes9x.pot` entry it lacks (empty `msgstr`), never overwriting existing translations. Every entry is a key; a string that already has an entry in other words (above) is not added again. It needs only Python, no gettext tools. Strings that reach `_L()`, `tr()` or `_()` through a variable need a row in its `TABLES`, or a marker (`N_`, `QT_TR_NOOP`) where they are defined; it warns about any such call it can't trace:
```sh
python3 i18n/extract_strings.py
```

## Adding or editing a translation
* Open `<lang>.po` in [poedit](https://poedit.net) (or a UTF-8 text editor) and
  fill in the empty `msgstr` lines, **or**
* create a new `<lang>.po` from `snes9x.pot` (e.g. `msgmerge`/poedit).

Avoid a region suffix unless genuinely needed: prefer `xx.po`; only add an
`xx_XX.po` for region-specific overrides, and only the differing messages.

## Source File Encoding
All `.po`/`.pot` files must be UTF-8 encoded.
