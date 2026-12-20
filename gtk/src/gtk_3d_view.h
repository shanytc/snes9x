/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#pragma once
#include "gtk_compat.h"
#include "common/video/layer_3d.hpp"

#include <cstdint>

/* View -> 3D (win32's Video > 3D): the SNES layers stacked in 3D in place of the
 * picture, turned with the mouse. The emulation is untouched. The switches are not
 * saved; the Settings window's amounts are, with the config. */
bool S9x3DViewOn();
void S9xSet3DView(bool on);
void S9xReset3DView();      // straight on, as when first switched on
bool S9x3DViewFrames();     // the planes' outlines and names (Toggle Backgrounds OSD)
void S9xSet3DViewFrames(bool on);
bool S9x3DViewDepth();      // Apply Depth: each layer a box, its pixels standing out
void S9xSet3DViewDepth(bool on);
bool S9x3DViewSmooth();     // Apply Smoothing: outlines rounded, pixel steps straightened
void S9xSet3DViewSmooth(bool on);
bool S9x3DViewAntiAlias();  // Apply AntiAliasing: the edges between surfaces smoothed
void S9xSet3DViewAntiAlias(bool on);
layer3d::Options &S9x3DOptions();   // the menu's switches and the Settings window's amounts
void S9xOpen3DSettings();           // View -> 3D Display -> Settings..., non-modal, live

/* For S9xDeinitUpdate: the 3D frame (RGB565, pitch in pixels) to show in place
 * of the game's; false: show the game's. */
bool S9x3DViewFrame(uint16_t **frame, int *width, int *height, int *pitch);

/* The drawing area's mouse while 3D is on: true when taken, so the SNES mouse
 * and light guns don't see it. */
bool S9x3DViewButton(GdkEventButton *event);
bool S9x3DViewMotion(GdkEventMotion *event);
bool S9x3DViewScroll(GdkEventScroll *event);
