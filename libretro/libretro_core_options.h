#ifndef LIBRETRO_CORE_OPTIONS_H__
#define LIBRETRO_CORE_OPTIONS_H__

#include <stdlib.h>
#include <string.h>

#include <libretro.h>
#include <retro_inline.h>

#ifndef HAVE_NO_LANGEXTRA
#include "libretro_core_options_intl.h"
#endif

/*
 ********************************
 * VERSION: 1.3
 ********************************
 *
 * - 1.3: Move translations to libretro_core_options_intl.h
 *        - libretro_core_options_intl.h includes BOM and utf-8
 *          fix for MSVC 2010-2013
 *        - Added HAVE_NO_LANGEXTRA flag to disable translations
 *          on platforms/compilers without BOM support
 * - 1.2: Use core options v1 interface when
 *        RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION is >= 1
 *        (previously required RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION == 1)
 * - 1.1: Support generation of core options v0 retro_core_option_value
 *        arrays containing options with a single value
 * - 1.0: First commit
*/

#ifdef __cplusplus
extern "C" {
#endif

/*
 ********************************
 * Core Option Definitions
 ********************************
*/

/* RETRO_LANGUAGE_ENGLISH */

/* Default language:
 * - All other languages must include the same keys and values
 * - Will be used as a fallback in the event that frontend language
 *   is not available
 * - Will be used as a fallback for any missing entries in
 *   frontend language definition */

struct retro_core_option_definition option_defs_us[] = {

   /* These variable names and possible values constitute an ABI with ZMZ (ZSNES Libretro player).
    * Changing "Show layer 1" is fine, but don't change "layer_1"/etc or the possible values ("Yes|No").
    * Adding more variables and rearranging them is safe. */

   {
      "snes9x_region",
      "Console Region (Reload Core)",
      "Specify which region the system is from. 'PAL' is 50hz, 'NTSC' is 60hz. Games will run faster or slower than normal if the incorrect region is selected.",
      {
         { "auto", "Auto" },
         { "ntsc", "NTSC" },
         { "pal",  "PAL" },
         { NULL, NULL},
      },
      "auto"
   },
   {
      "snes9x_gb_model",
      "Game Boy Model (Reload Game)",
      "Which console Game Boy content runs on, matching the Game Boy Model menu of the desktop builds. 'Automatic' takes the best console the cart says it was built for: an SGB-enhanced cart boots on a Super Game Boy BIOS, a color cart on the Game Boy Color, anything else on the Game Boy. The named entries pin one console the way the hardware does, so a plain Game Boy cart can still be run on a Super Game Boy for its border and palettes. The Super Game Boy entries need the matching BIOS in the system directory (sgb.sfc for SGB1, sgb2.sfc for SGB2) and drop back to Automatic without it; 'Super Game Boy Color' is experimental, is built on the SGB2 BIOS and takes SGB-enhanced carts only.",
      {
         { "auto", "Automatic (from the cart header)" },
         { "gb",   "Game Boy" },
         { "gbc",  "Game Boy Color" },
         { "sgb",  "Super Game Boy" },
         { "sgb2", "Super Game Boy 2" },
         { "sgbc", "Super Game Boy Color (Experimental)" },
         { NULL, NULL },
      },
      "auto"
   },
   {
      "snes9x_sgb_bios",
      "Super Game Boy BIOS Mode (Reload Game)",
      "Which Super Game Boy BIOS a Super Game Boy session runs on. 'Prefer SGB BIOS' uses a real SNES Super Game Boy BIOS placed in the system directory (sgb2.sfc / SGB2.sfc / sgb.sfc / SGB.sfc) for authentic SGB sound and borders - preferring SGB2 then SGB1 - and falls back to the built-in BIOS-less core if none is found. 'SGB1 BIOS only' restricts the search to an SGB1 BIOS. 'BIOS-less' never enters Super Game Boy mode and always runs the built-in Game Boy core directly. Which console the cart boots on is 'Game Boy Model'; this only orders the BIOS search it makes. Note: a color cart in Super Game Boy mode runs in monochrome DMG-compatibility mode, as it does on the hardware; the 'Super Game Boy Color' model is the exception.",
      {
         { "auto", "Prefer SGB BIOS (SGB2 > SGB1 > BIOS-less)" },
         { "sgb1", "SGB1 BIOS only" },
         { "off",  "BIOS-less (built-in core)" },
         { NULL, NULL },
      },
      "auto"
   },
   {
      "snes9x_gb_bios",
      "Game Boy / Color Boot ROM (Reload Game)",
      "Play the original power-on animation - the Nintendo logo scrolling down the screen, followed by the boot chime - before Game Boy and Game Boy Color content starts. Requires a boot ROM in the system directory: dmg_boot.bin (256 bytes) for Game Boy, cgb_boot.bin (2304 bytes) for Game Boy Color. None is bundled, and with no matching file present the cart simply starts immediately as before. 'When no SGB BIOS is in play' leaves Super Game Boy mode in charge whenever an SGB BIOS is also installed, since that has its own boot sequence; 'Prefer over SGB BIOS' runs GB/GBC content on its own console instead.",
      {
         { "auto",     "When no SGB BIOS is in play" },
         { "prefer",   "Prefer over SGB BIOS" },
         { "disabled", "Disabled" },
         { NULL, NULL },
      },
      "auto"
   },
   {
      "snes9x_gb_cgb_revision",
      "Game Boy Color Chip Revision (Reload Game)",
      "Which Game Boy Color CPU revision Game Boy Color content runs on, matching Game Boy Model > Chip Revision in the desktop builds. The revisions differ in a few audio and video timing details; 'CPU CGB C' is the unit Gambatte's hardware tests were recorded on.",
      {
         { "e", "CPU CGB E" },
         { "c", "CPU CGB C" },
         { "d", "CPU CGB D" },
         { NULL, NULL },
      },
      "e"
   },
   {
      "snes9x_gb_dmg_revision",
      "Game Boy Chip Revision (Reload Game)",
      "Which Game Boy CPU revision Game Boy content runs on. 'DMG-CPU-08' is the unit Gambatte's hardware tests were recorded on.",
      {
         { "auto",  "Automatic" },
         { "dmg08", "DMG-CPU-08" },
         { NULL, NULL },
      },
      "auto"
   },
   {
      "snes9x_gb_tilt_source",
      "Game Boy Tilt Input",
      "What tilts the console for tilt-sensor carts (Kirby Tilt 'n' Tumble, Command Master): the left analog stick of player 1, or the controller's or device's motion sensor where the frontend provides one. Player 1's X button is Tilt Flip (Kirby's jump) while such a cart runs.",
      {
         { "stick",  "Analog stick" },
         { "motion", "Motion sensor" },
         { NULL, NULL },
      },
      "stick"
   },
   {
      "snes9x_gb_tilt_sensitivity",
      "Game Boy Tilt Sensitivity",
      "How far the console tilts at a full stick push, or how much the motion sensor's tilt is scaled, in percent of 1 g. Command Master needs at least 70%.",
      {
         { "10", "10%" },   { "20", "20%" },   { "30", "30%" },   { "40", "40%" },
         { "50", "50%" },   { "60", "60%" },   { "70", "70%" },   { "80", "80%" },
         { "90", "90%" },   { "100", "100%" }, { "110", "110%" }, { "120", "120%" },
         { "130", "130%" }, { "140", "140%" }, { "150", "150%" }, { "160", "160%" },
         { "170", "170%" }, { "180", "180%" }, { "190", "190%" }, { "200", "200%" },
         { NULL, NULL },
      },
      "100"
   },
   {
      "snes9x_rumble_swap",
      "Swap Rumble Motors",
      "Swap the left and right rumble motors, for gamepads wired the other way round.",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      "snes9x_sgb_mix_volume_spc",
      "Super Game Boy: SPC Mix Volume",
      "Volume of the SNES SPC stream (the Super Game Boy BIOS sound engine - sound effects, voice clips, border jingles) when mixed under Game Boy audio in SGB BIOS mode. Only affects GB/SGB content; ignored by SNES games and in BIOS-less mode.",
      {
         { "0", NULL }, { "10", NULL }, { "20", NULL }, { "30", NULL },
         { "40", NULL }, { "50", NULL }, { "60", NULL }, { "70", NULL },
         { "80", NULL }, { "90", NULL }, { "100", NULL },
         { NULL, NULL },
      },
      "50"
   },
   {
      "snes9x_sgb_mix_volume_gb",
      "Super Game Boy: GB Mix Volume",
      "Volume of the Game Boy audio stream when running GB/SGB content. In SGB BIOS mode it is balanced against the SPC stream; in BIOS-less mode it acts as a plain Game Boy volume control (set to 100 for full-volume Game Boy).",
      {
         { "0", NULL }, { "10", NULL }, { "20", NULL }, { "30", NULL },
         { "40", NULL }, { "50", NULL }, { "60", NULL }, { "70", NULL },
         { "80", NULL }, { "90", NULL }, { "100", NULL },
         { NULL, NULL },
      },
      "50"
   },
   {
      "snes9x_aspect",
      "Preferred Aspect Ratio",
      "Choose the preferred content aspect ratio. This will only apply when RetroArch's aspect ratio is set to 'Core provided' in the Video settings.",
      {
         { "4:3",         NULL },
         { "4:3 scaled",  "4:3 (Preserved)" },
         { "uncorrected", "Uncorrected" },
         { "auto",        "Auto" },
         { "ntsc",        "NTSC" },
         { "pal",         "PAL" },
         { NULL, NULL},
      },
      "4:3"
   },
   {
      "snes9x_widescreen",
      "Widescreen",
      "Apply the built-in widescreen patch to supported games at the selected width. The patch is applied in memory only, and changing this option restarts the game. Unsupported games are unaffected.",
      {
         { "disabled", NULL },
         { "normal",   "Normal (16:9, 16:10)" },
         { "extra",    "Extra (16:9, 2:1)" },
         { "ultra",    "Ultra (2:1, 20.5:9, 21:9, 64:27) experimental" },
         { "hyper",    "Hyper (21:9, 64:27) experimental" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      "snes9x_overscan",
      "Crop Overscan",
      "Remove the ~8 pixel borders at the top and bottom of the screen, typically unused by games and hidden by the bezel of a standard-definition television. 'Auto' will attempt to detect and crop overscan based on the current content.",
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { "auto",     "Auto" },
         { NULL, NULL},
      },
      "enabled"
   },
   {
      "snes9x_gfx_hires",
      "Enable Hi-Res Mode",
      "Allow games to switch to hi-res mode (512x448) or force all content to output at 256x224 (with crushed pixels).",
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "enabled"
   },
   {
      "snes9x_hires_blend",
      "Hi-Res Blending",
      "Blend adjacent pixels when game switches to hi-res mode (512x448). Required for certain games that use hi-res mode to produce transparency effects (Kirby's Dream Land, Jurassic Park...).",
      {
         { "disabled", NULL },
         { "merge",    "Merge" },
         { "blur",     "Blur" },
         { NULL, NULL},
      },
      "disabled"
   },
   {
      "snes9x_bilinear_mode7",
      "Bilinear Mode 7",
      "Smooth the rotated and scaled Mode 7 backgrounds (F-Zero, Super Mario Kart, Pilotwings) by blending neighbouring pixels. Sprites and other layers stay sharp. A real SNES draws them blocky.",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL},
      },
      "disabled"
   },
   {
      "snes9x_blargg",
      "Blargg NTSC Filter",
      "Apply a video filter to mimic various NTSC TV signals.",
      {
         { "disabled",   NULL },
         { "monochrome", "Monochrome" },
         { "rf",         "RF" },
         { "composite",  "Composite" },
         { "s-video",    "S-Video" },
         { "rgb",        "RGB" },
         { NULL, NULL},
      },
      "disabled"
   },
   {
      "snes9x_audio_interpolation",
      "Audio Interpolation",
      "Apply an audio filter. 'Gaussian' reproduces the bass-heavy sound of the original hardware. 'Cubic' and 'Sinc' are less accurate, and preserve more of the high range.",
      {
         { "gaussian", "Gaussian" },
         { "cubic",    "Cubic" },
         { "sinc",     "Sinc" },
         { "none",     "None" },
         { "linear",   "Linear" },
         { NULL, NULL},
      },
      "gaussian"
   },
   {
      "snes9x_up_down_allowed",
      "Allow Opposing Directions",
      "Enabling this will allow pressing / quickly alternating / holding both left and right (or up and down) directions at the same time. This may cause movement-based glitches.",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      /* The code list after "last" is filled from system/barcodes.txt at start-up. */
      "snes9x_barcode_scan",
      "Barcode Battler II: Scan",
      "Pick a code when the game asks for a card, then close the menu. Codes listed one per line in system/barcodes.txt are offered too. Shown only for games that read the Barcode Battler.",
      {
         { "none",   "Pick a code" },
         { "random", "Random code" },
         { "last",   "Last code again" },
         { NULL, NULL },
      },
      "none"
   },
   {
      "snes9x_overclock_superfx",
      "SuperFX Overclocking",
      "SuperFX coprocessor frequency multiplier. Can improve frame rate or cause timing errors. Values under 100% can improve game performance on slow devices.",
      {
         { "50%",  NULL },
         { "60%",  NULL },
         { "70%",  NULL },
         { "80%",  NULL },
         { "90%",  NULL },
         { "100%", NULL },
         { "150%", NULL },
         { "200%", NULL },
         { "250%", NULL },
         { "300%", NULL },
         { "350%", NULL },
         { "400%", NULL },
         { "450%", NULL },
         { "500%", NULL },
         { NULL, NULL},
      },
      "100%"
   },
   {
      "snes9x_chip_dsp1",
      "DSP-1 Emulation",
      "How the DSP-1 chip runs (Pilotwings). 'Native (LLE)' is the chip itself, exact, with no file needed. 'Legacy (HLE)' is the old high-level code: fastest, but some games glitch. 'Firmware' runs the chip from its firmware, dsp1.bin or 'DSP1 (World) (Enhancement Chip).zip' in the system folder: exact but slower, and without the file the native chip runs. Applies on the next load (Restart Content).",
      {
         { "native",   "Native (LLE)" },
         { "legacy",   "Legacy (HLE)" },
         { "firmware", "Firmware" },
         { NULL, NULL },
      },
      "native"
   },
   {
      "snes9x_chip_dsp1b",
      "DSP-1B Emulation",
      "How the DSP-1B chip runs (the other DSP-1 games: Super Mario Kart, Ballz 3D, Lock On, Super Air Diver, Suzuka 8 Hours and more). 'Native (LLE)' is the chip itself, exact, with no file needed. 'Legacy (HLE)' is the old high-level code: fastest, but some games glitch. 'Firmware' runs the chip from its firmware, dsp1b.bin or 'DSP1 B (World) (Enhancement Chip).zip' in the system folder: exact but slower, and without the file the native chip runs. Applies on the next load (Restart Content).",
      {
         { "native",   "Native (LLE)" },
         { "legacy",   "Legacy (HLE)" },
         { "firmware", "Firmware" },
         { NULL, NULL },
      },
      "native"
   },
   {
      "snes9x_chip_dsp2",
      "DSP-2 Emulation",
      "How the DSP-2 chip runs (Dungeon Master). 'Native (LLE)' is the chip itself, exact, with no file needed. 'Legacy (HLE)' is the old high-level code: fastest, but some games glitch. 'Firmware' runs the chip from its firmware, dsp2.bin or 'DSP2 (World) (Enhancement Chip).zip' in the system folder: exact but slower, and without the file the native chip runs. Applies on the next load (Restart Content).",
      {
         { "native",   "Native (LLE)" },
         { "legacy",   "Legacy (HLE)" },
         { "firmware", "Firmware" },
         { NULL, NULL },
      },
      "native"
   },
   {
      "snes9x_chip_dsp3",
      "DSP-3 Emulation",
      "How the DSP-3 chip runs (SD Gundam GX). 'Native (LLE)' is the chip itself, exact, with no file needed. 'Legacy (HLE)' is the old high-level code: fastest, but some games glitch. 'Firmware' runs the chip from its firmware, dsp3.bin or 'DSP3 (Japan) (Enhancement Chip).zip' in the system folder: exact but slower, and without the file the native chip runs. Applies on the next load (Restart Content).",
      {
         { "native",   "Native (LLE)" },
         { "legacy",   "Legacy (HLE)" },
         { "firmware", "Firmware" },
         { NULL, NULL },
      },
      "native"
   },
   {
      "snes9x_chip_dsp4",
      "DSP-4 Emulation",
      "How the DSP-4 chip runs (Top Gear 3000). 'Native (LLE)' is the chip itself, exact, with no file needed. 'Legacy (HLE)' is the old high-level code: fastest, but some games glitch. 'Firmware' runs the chip from its firmware, dsp4.bin or 'DSP4 (World) (Enhancement Chip).zip' in the system folder: exact but slower, and without the file the native chip runs. Applies on the next load (Restart Content).",
      {
         { "native",   "Native (LLE)" },
         { "legacy",   "Legacy (HLE)" },
         { "firmware", "Firmware" },
         { NULL, NULL },
      },
      "native"
   },
   {
      "snes9x_chip_cx4",
      "Cx4 Emulation",
      "How the Cx4 chip runs (Mega Man X2 and X3). 'Native (LLE)' is the chip itself, exact, with no file needed. 'Legacy (HLE)' is the old high-level code: fastest, but some games glitch. 'Firmware' runs the chip from its data ROM, cx4.bin or 'CX4 (World) (Enhancement Chip).zip' in the system folder: exact but slower, and without the file the native chip runs. Applies on the next load (Restart Content).",
      {
         { "native",   "Native (LLE)" },
         { "legacy",   "Legacy (HLE)" },
         { "firmware", "Firmware" },
         { NULL, NULL },
      },
      "native"
   },
   {
      "snes9x_overclock_cycles",
      "Reduce Slowdown (Hack, Unsafe)",
      "Overclock SNES CPU. May cause games to crash! Use 'Light' for shorter loading times, 'Compatible' for most games exhibiting slowdown and 'Max' only if absolutely required (Gradius 3, Super R-type...).",
      {
         { "disabled",   NULL },
         { "light",      "Light" },
         { "compatible", "Compatible" },
         { "max",        "Max" },
         { NULL, NULL},
      },
      "disabled"
   },
   {
      "snes9x_reduce_sprite_flicker",
      "Reduce Flickering (Hack, Unsafe)",
      "Increases number of sprites that can be drawn simultaneously on screen.",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL},
      },
      "disabled"
   },
   {
      "snes9x_randomize_memory",
      "Randomize Memory (Unsafe)",
      "Randomizes system RAM upon start-up. Some games such as 'Super Off Road' use system RAM as a random number generator for item placement and AI behavior, to make gameplay more unpredictable.",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL},
      },
      "disabled"
   },
   {
      "snes9x_block_invalid_vram_access",
      "Block Invalid VRAM Access",
      "Some homebrew/ROM hacks require this option to be disabled for correct operation.",
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "enabled"
   },
   {
      "snes9x_echo_buffer_hack",
      "Echo Buffer Hack (Unsafe, only enable for old addmusic hacks)",
      "Some homebrew/ROM hacks require this option to be enabled for correct operation.",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL},
      },
      "disabled"
   },
   {
      "snes9x_show_lightgun_settings",
      "Show Light Gun Settings",
      "Enable configuration of Super Scope / Justifier / M.A.C.S. rifle input. NOTE: Quick Menu must be toggled for this setting to take effect.",
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "disabled"
   },
   {
      "snes9x_lightgun_mode",
      "Light Gun Mode",
      "Use a mouse-controlled 'Light Gun' or 'Touchscreen' input.",
      {
         { "Lightgun",    "Light Gun" },
         { "Touchscreen", NULL },
         { NULL, NULL},
      },
      "Lightgun"
   },
   {
      "snes9x_superscope_reverse_buttons",
      "Super Scope Reverse Trigger Buttons",
      "Swap the positions of the Super Scope 'Fire' and 'Cursor' buttons.",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL},
      },
      "disabled"
   },
   {
      "snes9x_superscope_crosshair",
      "Super Scope Crosshair",
      "Change the crosshair size on screen.",
      {
         { "0",  NULL },
         { "1",  NULL },
         { "2",  NULL },
         { "3",  NULL },
         { "4",  NULL },
         { "5",  NULL },
         { "6",  NULL },
         { "7",  NULL },
         { "8",  NULL },
         { "9",  NULL },
         { "10", NULL },
         { "11", NULL },
         { "12", NULL },
         { "13", NULL },
         { "14", NULL },
         { "15", NULL },
         { "16", NULL },
         { NULL, NULL},
      },
      "2"
   },
   {
      "snes9x_superscope_color",
      "Super Scope Color",
      "Change the crosshair color on screen.",
      {
         { "White",            NULL },
         { "White (blend)",    NULL },
         { "Red",              NULL },
         { "Red (blend)",      NULL },
         { "Orange",           NULL },
         { "Orange (blend)",   NULL },
         { "Yellow",           NULL },
         { "Yellow (blend)",   NULL },
         { "Green",            NULL },
         { "Green (blend)",    NULL },
         { "Cyan",             NULL },
         { "Cyan (blend)",     NULL },
         { "Sky",              NULL },
         { "Sky (blend)",      NULL },
         { "Blue",             NULL },
         { "Blue (blend)",     NULL },
         { "Violet",           NULL },
         { "Violet (blend)",   NULL },
         { "Pink",             NULL },
         { "Pink (blend)",     NULL },
         { "Purple",           NULL },
         { "Purple (blend)",   NULL },
         { "Black",            NULL },
         { "Black (blend)",    NULL },
         { "25% Grey",         NULL },
         { "25% Grey (blend)", NULL },
         { "50% Grey",         NULL },
         { "50% Grey (blend)", NULL },
         { "75% Grey",         NULL },
         { "75% Grey (blend)", NULL },
         { NULL, NULL},
      },
      "White"
   },
   {
      "snes9x_justifier1_crosshair",
      "Justifier 1 Crosshair",
      "Change the crosshair size on screen.",
      {
         { "0",  NULL },
         { "1",  NULL },
         { "2",  NULL },
         { "3",  NULL },
         { "4",  NULL },
         { "5",  NULL },
         { "6",  NULL },
         { "7",  NULL },
         { "8",  NULL },
         { "9",  NULL },
         { "10", NULL },
         { "11", NULL },
         { "12", NULL },
         { "13", NULL },
         { "14", NULL },
         { "15", NULL },
         { "16", NULL },
         { NULL, NULL},
      },
      "4"
   },
   {
      "snes9x_justifier1_color",
      "Justifier 1 Color",
      "Change the crosshair color on screen.",
      {
         { "Blue",             NULL },
         { "Blue (blend)",     NULL },
         { "Violet",           NULL },
         { "Violet (blend)",   NULL },
         { "Pink",             NULL },
         { "Pink (blend)",     NULL },
         { "Purple",           NULL },
         { "Purple (blend)",   NULL },
         { "Black",            NULL },
         { "Black (blend)",    NULL },
         { "25% Grey",         NULL },
         { "25% Grey (blend)", NULL },
         { "50% Grey",         NULL },
         { "50% Grey (blend)", NULL },
         { "75% Grey",         NULL },
         { "75% Grey (blend)", NULL },
         { "White",            NULL },
         { "White (blend)",    NULL },
         { "Red",              NULL },
         { "Red (blend)",      NULL },
         { "Orange",           NULL },
         { "Orange (blend)",   NULL },
         { "Yellow",           NULL },
         { "Yellow (blend)",   NULL },
         { "Green",            NULL },
         { "Green (blend)",    NULL },
         { "Cyan",             NULL },
         { "Cyan (blend)",     NULL },
         { "Sky",              NULL },
         { "Sky (blend)",      NULL },
         { NULL, NULL},
      },
      "Blue"
   },
   {
      "snes9x_justifier2_crosshair",
      "Justifier 2 Crosshair",
      "Change the crosshair size on screen.",
      {
         { "0",  NULL },
         { "1",  NULL },
         { "2",  NULL },
         { "3",  NULL },
         { "4",  NULL },
         { "5",  NULL },
         { "6",  NULL },
         { "7",  NULL },
         { "8",  NULL },
         { "9",  NULL },
         { "10", NULL },
         { "11", NULL },
         { "12", NULL },
         { "13", NULL },
         { "14", NULL },
         { "15", NULL },
         { "16", NULL },
         { NULL, NULL},
      },
      "4"
   },
   {
      "snes9x_justifier2_color",
      "Justifier 2 Color",
      "Change the crosshair color on screen.",
      {
         { "Pink",             NULL },
         { "Pink (blend)",     NULL },
         { "Purple",           NULL },
         { "Purple (blend)",   NULL },
         { "Black",            NULL },
         { "Black (blend)",    NULL },
         { "25% Grey",         NULL },
         { "25% Grey (blend)", NULL },
         { "50% Grey",         NULL },
         { "50% Grey (blend)", NULL },
         { "75% Grey",         NULL },
         { "75% Grey (blend)", NULL },
         { "White",            NULL },
         { "White (blend)",    NULL },
         { "Red",              NULL },
         { "Red (blend)",      NULL },
         { "Orange",           NULL },
         { "Orange (blend)",   NULL },
         { "Yellow",           NULL },
         { "Yellow (blend)",   NULL },
         { "Green",            NULL },
         { "Green (blend)",    NULL },
         { "Cyan",             NULL },
         { "Cyan (blend)",     NULL },
         { "Sky",              NULL },
         { "Sky (blend)",      NULL },
         { "Blue",             NULL },
         { "Blue (blend)",     NULL },
         { "Violet",           NULL },
         { "Violet (blend)",   NULL },
         { NULL, NULL},
      },
      "Pink"
   },
   {
      "snes9x_rifle_crosshair",
      "M.A.C.S. Rifle Crosshair",
      "Change the crosshair size on screen.",
      {
         { "0",  NULL },
         { "1",  NULL },
         { "2",  NULL },
         { "3",  NULL },
         { "4",  NULL },
         { "5",  NULL },
         { "6",  NULL },
         { "7",  NULL },
         { "8",  NULL },
         { "9",  NULL },
         { "10", NULL },
         { "11", NULL },
         { "12", NULL },
         { "13", NULL },
         { "14", NULL },
         { "15", NULL },
         { "16", NULL },
         { NULL, NULL},
      },
      "2"
   },
   {
      "snes9x_rifle_color",
      "M.A.C.S. Rifle Color",
      "Change the crosshair color on screen.",
      {
         { "White",            NULL },
         { "White (blend)",    NULL },
         { "Red",              NULL },
         { "Red (blend)",      NULL },
         { "Orange",           NULL },
         { "Orange (blend)",   NULL },
         { "Yellow",           NULL },
         { "Yellow (blend)",   NULL },
         { "Green",            NULL },
         { "Green (blend)",    NULL },
         { "Cyan",             NULL },
         { "Cyan (blend)",     NULL },
         { "Sky",              NULL },
         { "Sky (blend)",      NULL },
         { "Blue",             NULL },
         { "Blue (blend)",     NULL },
         { "Violet",           NULL },
         { "Violet (blend)",   NULL },
         { "Pink",             NULL },
         { "Pink (blend)",     NULL },
         { "Purple",           NULL },
         { "Purple (blend)",   NULL },
         { "Black",            NULL },
         { "Black (blend)",    NULL },
         { "25% Grey",         NULL },
         { "25% Grey (blend)", NULL },
         { "50% Grey",         NULL },
         { "50% Grey (blend)", NULL },
         { "75% Grey",         NULL },
         { "75% Grey (blend)", NULL },
         { NULL, NULL},
      },
      "White"
   },
   {
      "snes9x_show_advanced_av_settings",
      "Show Advanced Audio/Video Settings",
      "Enable configuration of low-level video layer / GFX effect / audio channel parameters. NOTE: Quick Menu must be toggled for this setting to take effect.",
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "disabled"
   },
   {
      "snes9x_layer_1",
      "Show Layer 1",
      NULL,
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "enabled"
   },
   {
      "snes9x_layer_2",
      "Show Layer 2",
      NULL,
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "enabled"
   },
   {
      "snes9x_layer_3",
      "Show Layer 3",
      NULL,
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "enabled"
   },
   {
      "snes9x_layer_4",
      "Show Layer 4",
      NULL,
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "enabled"
   },
   {
      "snes9x_layer_5",
      "Show Sprite Layer",
      NULL,
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "enabled"
   },
   {
      "snes9x_backdrop",
      "Backdrop",
      "Replace the color behind every layer, so hidden layers show what they cover (for map ripping). 'Checkerboard' scrolls with the hidden layer. Applies to SNES and Game Boy games.",
      {
         { "off",     "Game's Own" },
         { "magenta", "Magenta" },
         { "green",   "Green" },
         { "cyan",    "Cyan" },
         { "checker", "Checkerboard" },
         { NULL, NULL },
      },
      "off"
   },
   {
      "snes9x_gb_layer_bg",
      "Show Game Boy Background",
      NULL,
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "enabled"
   },
   {
      "snes9x_gb_layer_window",
      "Show Game Boy Window",
      NULL,
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "enabled"
   },
   {
      "snes9x_gb_layer_sprites",
      "Show Game Boy Sprites",
      NULL,
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "enabled"
   },
   {
      "snes9x_gfx_clip",
      "Enable Graphic Clip Windows",
      NULL,
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "enabled"
   },
   {
      "snes9x_gfx_transp",
      "Enable Transparency Effects",
      NULL,
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "enabled"
   },
   {
      "snes9x_sndchan_1",
      "Enable Sound Channel 1",
      NULL,
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "enabled"
   },
   {
      "snes9x_sndchan_2",
      "Enable Sound Channel 2",
      NULL,
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "enabled"
   },
   {
      "snes9x_sndchan_3",
      "Enable Sound Channel 3",
      NULL,
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "enabled"
   },
   {
      "snes9x_sndchan_4",
      "Enable Sound Channel 4",
      NULL,
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "enabled"
   },
   {
      "snes9x_sndchan_5",
      "Enable Sound Channel 5",
      NULL,
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "enabled"
   },
   {
      "snes9x_sndchan_6",
      "Enable Sound Channel 6",
      NULL,
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "enabled"
   },
   {
      "snes9x_sndchan_7",
      "Enable Sound Channel 7",
      NULL,
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "enabled"
   },
   {
      "snes9x_sndchan_8",
      "Enable Sound Channel 8",
      NULL,
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "enabled"
   },
   { NULL, NULL, NULL, {{0}}, NULL },
};

/*
 ********************************
 * Language Mapping
 ********************************
*/

#ifndef HAVE_NO_LANGEXTRA
struct retro_core_option_definition *option_defs_intl[RETRO_LANGUAGE_LAST] = {
   option_defs_us, /* RETRO_LANGUAGE_ENGLISH */
   NULL,           /* RETRO_LANGUAGE_JAPANESE */
   NULL,           /* RETRO_LANGUAGE_FRENCH */
   NULL,           /* RETRO_LANGUAGE_SPANISH */
   NULL,           /* RETRO_LANGUAGE_GERMAN */
   NULL,           /* RETRO_LANGUAGE_ITALIAN */
   NULL,           /* RETRO_LANGUAGE_DUTCH */
   NULL,           /* RETRO_LANGUAGE_PORTUGUESE_BRAZIL */
   NULL,           /* RETRO_LANGUAGE_PORTUGUESE_PORTUGAL */
   NULL,           /* RETRO_LANGUAGE_RUSSIAN */
   NULL,           /* RETRO_LANGUAGE_KOREAN */
   NULL,           /* RETRO_LANGUAGE_CHINESE_TRADITIONAL */
   NULL,           /* RETRO_LANGUAGE_CHINESE_SIMPLIFIED */
   NULL,           /* RETRO_LANGUAGE_ESPERANTO */
   NULL,           /* RETRO_LANGUAGE_POLISH */
   NULL,           /* RETRO_LANGUAGE_VIETNAMESE */
   NULL,           /* RETRO_LANGUAGE_ARABIC */
   NULL,           /* RETRO_LANGUAGE_GREEK */
   option_defs_tr, /* RETRO_LANGUAGE_TURKISH */
};
#endif

/*
 ********************************
 * Functions
 ********************************
*/

/* Handles configuration/setting of core options.
 * Should be called as early as possible - ideally inside
 * retro_set_environment(), and no later than retro_load_game()
 * > defs: option_defs_us, or a copy with options added at run time
 * > We place the function body in the header to avoid the
 *   necessity of adding more .c files (i.e. want this to
 *   be as painless as possible for core devs)
 */

static INLINE void libretro_set_core_options(retro_environment_t environ_cb,
                                             struct retro_core_option_definition *defs)
{
   unsigned version = 0;

   if (!environ_cb)
      return;

   if (environ_cb(RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION, &version) && (version >= 1))
   {
#ifndef HAVE_NO_LANGEXTRA
      struct retro_core_options_intl core_options_intl;
      unsigned language = 0;

      core_options_intl.us    = defs;
      core_options_intl.local = NULL;

      if (environ_cb(RETRO_ENVIRONMENT_GET_LANGUAGE, &language) &&
          (language < RETRO_LANGUAGE_LAST) && (language != RETRO_LANGUAGE_ENGLISH))
         core_options_intl.local = option_defs_intl[language];

      environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL, &core_options_intl);
#else
      environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS, defs);
#endif
   }
   else
   {
      size_t i;
      size_t option_index              = 0;
      size_t num_options               = 0;
      struct retro_variable *variables = NULL;
      char **values_buf                = NULL;

      /* Determine number of options
       * > Note: We are going to skip a number of irrelevant
       *   core options when building the retro_variable array,
       *   but we'll allocate space for all of them. The difference
       *   in resource usage is negligible, and this allows us to
       *   keep the code 'cleaner' */
      while (true)
      {
         if (defs[num_options].key)
            num_options++;
         else
            break;
      }

      /* Allocate arrays */
      variables  = (struct retro_variable *)calloc(num_options + 1, sizeof(struct retro_variable));
      values_buf = (char **)calloc(num_options, sizeof(char *));

      if (!variables || !values_buf)
         goto error;

      /* Copy parameters from defs array */
      for (i = 0; i < num_options; i++)
      {
         const char *key                        = defs[i].key;
         const char *desc                       = defs[i].desc;
         const char *default_value              = defs[i].default_value;
         struct retro_core_option_value *values = defs[i].values;
         size_t buf_len                         = 3;
         size_t default_index                   = 0;

         values_buf[i] = NULL;

         /* Skip options that are irrelevant when using the
          * old style core options interface */
         if ((strcmp(key, "snes9x_show_lightgun_settings") == 0) ||
             (strcmp(key, "snes9x_show_advanced_av_settings") == 0))
            continue;

         if (desc)
         {
            size_t num_values = 0;

            /* Determine number of values */
            while (true)
            {
               if (values[num_values].value)
               {
                  /* Check if this is the default value */
                  if (default_value)
                     if (strcmp(values[num_values].value, default_value) == 0)
                        default_index = num_values;

                  buf_len += strlen(values[num_values].value);
                  num_values++;
               }
               else
                  break;
            }

            /* Build values string */
            if (num_values > 0)
            {
               size_t j;

               buf_len += num_values - 1;
               buf_len += strlen(desc);

               values_buf[i] = (char *)calloc(buf_len, sizeof(char));
               if (!values_buf[i])
                  goto error;

               strcpy(values_buf[i], desc);
               strcat(values_buf[i], "; ");

               /* Default value goes first */
               strcat(values_buf[i], values[default_index].value);

               /* Add remaining values */
               for (j = 0; j < num_values; j++)
               {
                  if (j != default_index)
                  {
                     strcat(values_buf[i], "|");
                     strcat(values_buf[i], values[j].value);
                  }
               }
            }
         }

         variables[option_index].key   = key;
         variables[option_index].value = values_buf[i];
         option_index++;
      }

      /* Set variables */
      environ_cb(RETRO_ENVIRONMENT_SET_VARIABLES, variables);

error:

      /* Clean up */
      if (values_buf)
      {
         for (i = 0; i < num_options; i++)
         {
            if (values_buf[i])
            {
               free(values_buf[i]);
               values_buf[i] = NULL;
            }
         }

         free(values_buf);
         values_buf = NULL;
      }

      if (variables)
      {
         free(variables);
         variables = NULL;
      }
   }
}

#ifdef __cplusplus
}
#endif

#endif
