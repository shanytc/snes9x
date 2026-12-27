#pragma once

#include <algorithm>
#include <chrono>
#include <cstdio>

#include "snes9x.h"
#include "display.h"
#include "gfx.h"

#ifdef RETROACHIEVEMENTS_SUPPORT
#include "retroachievements.h"
#endif

/* Emulation speed for the Qt and GTK ports: the Speed +/- hotkeys, and who
 * paces a game that is not running at 100%. win32 has its own copy of the
 * steps (NextSpeedStep in wsnes9x.cpp); keep the two alike. */

inline uint32 S9xNormalFrameTime()
{
    return Settings.PAL ? Settings.FrameTimePAL : Settings.FrameTimeNTSC;
}

// The speed the hotkeys chose, in percent of the console's normal speed.
inline int S9xSpeedPercent()
{
    if (!Settings.FrameTime)
        return 100;
    return (int)((S9xNormalFrameTime() * 100ull + Settings.FrameTime / 2) / Settings.FrameTime);
}

// Fast-forwarding, or at a speed other than 100%. S9xSyncSpeed then paces the
// game by itself, and the display's and sound's normal-speed waits stand aside.
inline bool S9xSpeedPaced()
{
    return Settings.TurboMode ||
           (S9xSpeedPercent() != 100 && !Settings.NetPlay && !Settings.NetPlayServer);
}

// One step up (1) or down (-1), or back to 100% (0), with win32's message.
inline void S9xStepSpeed(int direction)
{
    static const uint32 steps[] = {
        2, 3, 6, 13, 25, 50, 83, 100, 150, 200, 300, 400, 500, 600, 700, 800, 900, 1000
    };
    const int count = sizeof(steps) / sizeof(steps[0]);
    const uint32 normal = S9xNormalFrameTime();

    uint32 frame_time = direction ? Settings.FrameTime : normal;
    for (int i = 0; direction && i < count; i++)
    {
        const uint32 percent = steps[direction > 0 ? i : count - 1 - i];
        const uint32 time = (normal * 100 + percent / 2) / percent;
        if (direction > 0 ? time < Settings.FrameTime : time > Settings.FrameTime)
        {
            frame_time = time;
            break;
        }
    }

#ifdef RETROACHIEVEMENTS_SUPPORT
    // Hardcore allows running faster than 100%, never slower.
    if (direction < 0 && frame_time > normal && RA_IsHardcoreModeActive())
    {
        S9xSetInfoString("Slow motion is not allowed in Hardcore mode");
        return;
    }
#endif

    Settings.FrameTime = frame_time;
    char text[64];
    snprintf(text, sizeof(text), "Speed: %d%% (%.1f ms/frame)", S9xSpeedPercent(), frame_time * 0.001);
    S9xSetInfoString(text);
}

/* Above 100% there are more frames than the monitor shows, and with vsync each
 * one presented waits for it, which would hold the game to the refresh rate.
 * (Game Boy games draw every frame, whatever S9xSyncSpeed asks to skip.) So
 * show about 55 a second, a little under 60 Hz, and drop the rest. */
class S9xPresentLimiter
{
  public:
    bool drop()
    {
        using namespace std::chrono;
        const auto interval = microseconds(18000);
        const auto now = steady_clock::now();
        if (Settings.Paused || !S9xSpeedPaced() ||
            (!Settings.TurboMode && S9xSpeedPercent() < 100))
        {
            due = started = now;
            return false;
        }
        if (now < due)
            return true;
        due = std::max(due + interval, now);
        started = now;
        return false;
    }

    // Once the frame is shown. If the display made it wait long, the game runs
    // for as long again before the next one, or it would run at the display's pace.
    void shown()
    {
        const auto now = std::chrono::steady_clock::now();
        due = std::max(due, now + (now - started));
    }

  private:
    std::chrono::steady_clock::time_point due{}, started = std::chrono::steady_clock::now();
};
