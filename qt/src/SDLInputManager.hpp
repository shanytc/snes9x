#pragma once

#include "SDL3/SDL.h"
#include <map>
#include <vector>
#include <string>
#include <optional>

struct SDLInputDevice
{
    bool open(int joystick_num);

    int index;
    int sdl_joystick_number;
    bool is_gamepad;
    SDL_Gamepad *gamepad = nullptr;
    SDL_Joystick *joystick = nullptr;
    SDL_JoystickID instance_id = 0;
    int num_buttons;
    int num_axes;
    int num_hats;

    struct Axis
    {
        int16_t initial;
        int last;
    };
    std::vector<Axis> axes;

    struct Hat
    {
        uint8_t state;
    };
    std::vector<Hat> hats;
};

struct SDLInputManager
{
    SDLInputManager();
    ~SDLInputManager();

    std::optional<SDL_Event> processEvent();
    std::vector<std::pair<int, std::string>> getXInputControllers();
    void clearEvents();
    void addDevice(int i);
    void removeDevice(int i);
    void printDevices();
    int findFirstOpenIndex();
    static std::map<std::pair<int, int>, SDL_GamepadBinding> getXInputButtonBindings(SDL_Gamepad *gamepad);

    struct DiscreteAxisEvent
    {
        int joystick_num;
        int axis;
        int direction;
        int pressed;
    };
    std::vector<DiscreteAxisEvent> discretizeJoyAxisEvent(SDL_Event &event, int threshold_percent = 33);

    struct DiscreteHatEvent
    {
        int joystick_num;
        int hat;
        int direction;
        bool pressed;
    };
    std::vector<DiscreteHatEvent> discretizeHatEvent(SDL_Event &event);

    // Game Boy tilt, as win32's SDLInput: the left stick of the furthest-pushed
    // gamepad (x, y in -1..1, dead zone rescaled away), or the first gamepad
    // motion sensor's tilt (x, y in g). False when there is no such device.
    bool getTiltStick(float *x, float *y);
    bool getTiltMotion(float *x, float *y);

    // Rumble on the device in binding slot `index` (SDLInputDevice::index).
    // low/high = left/right motor; `swap` swaps them for pads wired the other way.
    SDLInputDevice *deviceByIndex(int index);
    static bool hasRumble(const SDLInputDevice &device);
    static bool rumble(SDLInputDevice &device, uint16_t low, uint16_t high, uint32_t ms, bool swap);
    // A test shake: "" when sent, otherwise what went wrong.
    static std::string testRumble(SDLInputDevice &device, bool left, bool right, bool swap);

    std::map<SDL_JoystickID, SDLInputDevice> devices;
};
