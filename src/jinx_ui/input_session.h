// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace InputCommon {
class InputSubsystem;
}

namespace JinxUi {

/// The emulator's own input layer (input_common: SDL, Joy-Con, GameCube adapter, Deck HID motion)
/// running inside the front end, for the controller screens: mapping one button and Auto-map.
/// It exists only while such a step runs. Opening it takes the controllers away from menu
/// navigation (Shell::releaseGamepads) so SDL is started the way a game starts it, with the same
/// hints and the same environment (Steam's SDL_GAMECONTROLLER_IGNORE_DEVICES and the rest are read
/// by SDL itself, as in the game). Close() stops everything, releases every SDL device, puts the
/// SDL hints back as menu navigation had them, and gives the controllers back to the menus.
class InputSession {
public:
    InputSession();
    ~InputSession();

    InputSession(const InputSession&) = delete;
    InputSession& operator=(const InputSession&) = delete;

    InputCommon::InputSubsystem& Input() {
        return *input;
    }

    /// Hands new SDL events to the engines. Call often (every 20 ms) while the session is open.
    void Pump();
    /// True while any button or hat of an SDL controller is held. Mapping starts only after
    /// everything is let go, or the release of the button that opened the dialog would count.
    bool AnyButtonHeld() const;
    /// `resume_menus` false is for application exit, when the menus are gone too.
    void Close(bool resume_menus = true);

private:
    std::unique_ptr<InputCommon::InputSubsystem> input;
    /// The SDL hints input_common changes, with the value they had before (null: none was set)
    std::vector<std::pair<const char*, std::pair<bool, std::string>>> saved_hints;
    bool open = false;
};

} // namespace JinxUi
