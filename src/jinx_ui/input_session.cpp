// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <SDL3/SDL.h>

#include "game_launcher.h"
#include "input_common/main.h"
#include "input_session.h"
#include "shell.h"

namespace JinxUi {

namespace {

/// Every hint SDLDriver's constructor sets (input_common/drivers/sdl_driver.cpp). They stay set in
/// the process after the driver is gone, and menu navigation must not run with them.
constexpr const char* kDriverHints[] = {
    SDL_HINT_APP_NAME,
    SDL_HINT_JOYSTICK_RAWINPUT,
    SDL_HINT_JOYSTICK_HIDAPI_STEAM,
    SDL_HINT_GAMECONTROLLER_SENSOR_FUSION,
    SDL_HINT_AUTO_UPDATE_SENSORS,
    SDL_HINT_JOYSTICK_ENHANCED_REPORTS,
    SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS,
    SDL_HINT_JOYSTICK_HIDAPI_JOY_CONS,
    SDL_HINT_JOYSTICK_HIDAPI_JOYCON_HOME_LED,
    SDL_HINT_JOYSTICK_HIDAPI_COMBINE_JOY_CONS,
    SDL_HINT_JOYSTICK_HIDAPI_VERTICAL_JOY_CONS,
    SDL_HINT_JOYSTICK_HIDAPI_SWITCH,
    SDL_HINT_JOYSTICK_HIDAPI_SWITCH_HOME_LED,
    SDL_HINT_JOYSTICK_HIDAPI_SWITCH_PLAYER_LED,
    SDL_HINT_JOYSTICK_HIDAPI_XBOX,
};

} // namespace

InputSession::InputSession() {
    // Menu navigation holds SDL's gamepad subsystem; with it closed, SDLDriver starts SDL itself
    // after setting its hints, exactly as in the game process
    Shell::instance()->releaseGamepads();
    for (const char* name : kDriverHints) {
        const char* value = SDL_GetHint(name);
        saved_hints.emplace_back(name, std::make_pair(value != nullptr, value ? value : ""));
    }
    input = std::make_unique<InputCommon::InputSubsystem>();
    input->Initialize();
    open = true;
}

InputSession::~InputSession() {
    Close();
}

void InputSession::Pump() {
    if (!open) {
        return;
    }
    input->PumpEvents();
    // The engines get the events through SDL's event watch while they are pumped; nobody reads
    // SDL's own queue here, so drop what is left in it
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
}

bool InputSession::AnyButtonHeld() const {
    if (!open) {
        return false;
    }
    int count = 0;
    SDL_JoystickID* ids = SDL_GetJoysticks(&count);
    if (!ids) {
        return false;
    }
    bool held = false;
    for (int i = 0; i < count && !held; ++i) {
        // Only the ones input_common opened; nothing new is opened here
        SDL_Joystick* joystick = SDL_GetJoystickFromID(ids[i]);
        if (!joystick) {
            continue;
        }
        for (int b = 0; b < SDL_GetNumJoystickButtons(joystick) && !held; ++b) {
            held = SDL_GetJoystickButton(joystick, b);
        }
        for (int h = 0; h < SDL_GetNumJoystickHats(joystick) && !held; ++h) {
            held = SDL_GetJoystickHat(joystick, h) != SDL_HAT_CENTERED;
        }
    }
    SDL_free(ids);
    return held;
}

void InputSession::Close(bool resume_menus) {
    if (!open) {
        return;
    }
    open = false;
    input->StopMapping();
    // Closes every device and, as SDL was started by the driver, quits SDL's joystick subsystem
    input->Shutdown();
    input.reset();
    for (const auto& [name, value] : saved_hints) {
        if (value.first) {
            SDL_SetHint(name, value.second.c_str());
        } else {
            SDL_ResetHint(name);
        }
    }
    if (resume_menus && !GameLauncher::instance()->running()) {
        Shell::instance()->resumeGamepads();
    }
}

} // namespace JinxUi
