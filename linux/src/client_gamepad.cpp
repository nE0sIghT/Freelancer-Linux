#include "client_gamepad.h"

#include "client_environment.h"
#include "common_cobject.h"
#include "globals.h"
#include "hud_command_dispatch.h"
#include "hud_targetable_objects.h"
#include "input_manager.h"
#include "menu_keymap_config.h"
#include "menu_universe_base.h"
#include "nn_modal.h"
#include "player_behavior.h"
#include "player_spawn.h"
#include "space_letterbox.h"
#include "space_state.h"
#include "win3d.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace
{
    struct Axes
    {
        float X = 0.0f;
        float Y = 0.0f;
    };

    std::unique_ptr<SDL_Gamepad, decltype(&SDL_CloseGamepad)> Pad(nullptr, SDL_CloseGamepad);
    std::uint32_t PreviousButtons = 0;
    bool PreviousTrigger = false;
    bool Armed = false;
    bool FlightActive = false;
    bool FireHeld = false;
    bool Boosting = false;
    int Strafe = 0;
    Axes Aim;

    bool Enabled()
    {
        static const bool Enabled = [] {
            const char* const Value = std::getenv("FREELANCER_GAMEPAD");
            return Value && std::strcmp(Value, "1") == 0 && SDL_InitSubSystem(SDL_INIT_GAMEPAD);
        }();
        return Enabled;
    }

    Axes ReadStick(SDL_GamepadAxis XAxis, SDL_GamepadAxis YAxis)
    {
        float const X = SDL_GetGamepadAxis(Pad.get(), XAxis) / 32768.0f;
        float const Y = SDL_GetGamepadAxis(Pad.get(), YAxis) / 32768.0f;
        float const Length = std::hypot(X, Y);
        constexpr float Deadzone = 0.16f;
        if (Length <= Deadzone)
            return {};
        float const Travel = std::min(1.0f, (Length - Deadzone) / (1.0f - Deadzone));
        return {X * Travel / Length, Y * Travel / Length};
    }

    std::uint32_t Button(SDL_GamepadButton Id)
    {
        return std::uint32_t{1} << Id;
    }

    std::uint32_t ReadButtons()
    {
        static_assert(SDL_GAMEPAD_BUTTON_COUNT <= 32);
        std::uint32_t Result = 0;
        for (int Index = 0; Index < SDL_GAMEPAD_BUTTON_COUNT; ++Index)
        {
            auto const Id = static_cast<SDL_GamepadButton>(Index);
            if (SDL_GetGamepadButton(Pad.get(), Id))
                Result |= Button(Id);
        }
        return Result;
    }

    CShip* SpaceShip()
    {
        if (g_client.current_state != GetSpaceState())
            return nullptr;
        return static_cast<CShip*>(GetPlayerShipObject());
    }

    void StopFlight()
    {
        if (FlightActive && SpaceShip())
        {
            if (Boosting)
                SetPlayerAfterburner(false);
            if (Strafe)
                SetPlayerStrafeBurst(0);
        }
        Boosting = false;
        Strafe = 0;
        FireHeld = false;
        FlightActive = false;
    }

    void Dispatch(char const* Name)
    {
        FHudCmdRecord* const Record = HudCommandRecord();
        FHudCmdRecord const Saved = *Record;
        *Record = {};
        Record->Byte18 = 1;
        HudDispatchCommand(KeyMapGetActionNicknameId(Name), 1);
        *Record = Saved;
    }
}

void ClientGamepadUseKeyboardMouse()
{
    StopFlight();
    Armed = false;
}

void ClientGamepadUpdate(float DeltaSeconds)
{
    if (!Enabled())
        return;

    if (Pad && !SDL_GamepadConnected(Pad.get()))
    {
        ClientGamepadUseKeyboardMouse();
        Pad.reset();
    }
    if (!Pad)
    {
        if (!SDL_HasGamepad())
            return;
        int Count = 0;
        SDL_JoystickID* const Ids = SDL_GetGamepads(&Count);
        for (int Index = 0; Index < Count && !Pad; ++Index)
            Pad.reset(SDL_OpenGamepad(Ids[Index]));
        SDL_free(Ids);
        if (!Pad)
            return;
    }

    if (GetForegroundWindow() != g_client.window || !ClientInputIsActive())
    {
        ClientGamepadUseKeyboardMouse();
        return;
    }

    Axes const Right = ReadStick(SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY);
    Axes const Left = ReadStick(SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY);
    std::uint32_t const Buttons = ReadButtons();
    bool const Trigger = SDL_GetGamepadAxis(Pad.get(), SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 12000;
    bool const LeftTrigger = SDL_GetGamepadAxis(Pad.get(), SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 12000;
    std::uint32_t const Pressed = Buttons & ~PreviousButtons;
    bool const TargetPressed = LeftTrigger && !PreviousTrigger;
    PreviousButtons = Buttons;
    PreviousTrigger = LeftTrigger;

    if (!Armed)
    {
        Armed = Buttons == 0 && !Trigger && !LeftTrigger &&
            Right.X == 0.0f && Right.Y == 0.0f && Left.X == 0.0f && Left.Y == 0.0f;
        return;
    }

    auto* const Ship = SpaceShip();
    bool const InFlight = Ship && !G_bNnScreenUp && G_ModalCaptureCount == 0 &&
        !Win3DAnyCaptured() && !IsClientServerTickPaused() && !IsClientLocationInTransition() &&
        GetLetterboxAmount() == 0.0f && GetLetterboxTarget() == 0.0f &&
        !Ship->is_control_excluded(4u) && !Ship->is_using_tradelane();
    if (!InFlight)
    {
        if (FlightActive)
            ClientGamepadUseKeyboardMouse();
        return;
    }

    if (!FlightActive)
    {
        if (Pressed == 0 && !Trigger && !TargetPressed &&
            Right.X == 0.0f && Right.Y == 0.0f && Left.X == 0.0f && Left.Y == 0.0f)
            return;
        Aim = {};
        FlightActive = true;
    }

    if (Pressed & Button(SDL_GAMEPAD_BUTTON_RIGHT_STICK))
        ToggleMouseFlightLock();

    if (IsMouseFlightLocked())
        Aim = Right;
    else
    {
        constexpr float CursorSpeed = 1.7f;
        Aim.X = std::clamp(Aim.X + Right.X * CursorSpeed * DeltaSeconds, -1.0f, 1.0f);
        Aim.Y = std::clamp(Aim.Y + Right.Y * CursorSpeed * DeltaSeconds, -1.0f, 1.0f);
    }

    if (Left.Y != 0.0f && std::abs(Left.Y) >= std::abs(Left.X))
    {
        if (Left.Y > 0.0f && GetPlayerEngineCruiseActive())
            SetPlayerCruise(false);
        SetPlayerThrottle(std::clamp(GetLastPlayerThrottle() - Left.Y * DeltaSeconds, 0.0f, 1.0f));
    }

    int const StrafeDirection = std::abs(Left.X) > std::abs(Left.Y) ?
        (Left.X < 0.0f ? 1 : 2) : 0;
    if (StrafeDirection != Strafe)
    {
        SetPlayerStrafeBurst(StrafeDirection);
        Strafe = StrafeDirection;
    }
    bool const Boost = (Buttons & Button(SDL_GAMEPAD_BUTTON_LEFT_STICK)) != 0;
    if (Boost != Boosting)
    {
        SetPlayerAfterburner(Boost);
        Boosting = Boost;
    }
    FireHeld = Trigger;

    if ((Pressed & Button(SDL_GAMEPAD_BUTTON_SOUTH)) && G_HudTargetableObjects)
        G_HudTargetableObjects->SelectGamepadTarget();
    if (TargetPressed)
        Dispatch("USER_CLOSEST_ENEMY");

    constexpr struct
    {
        SDL_GamepadButton Id;
        char const* Command;
    } Commands[] = {
        {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, "USER_LAUNCH_MISSILES"},
        {SDL_GAMEPAD_BUTTON_EAST, "USER_CANCEL"},
        {SDL_GAMEPAD_BUTTON_WEST, "USER_MANEUVER_DOCK"},
        {SDL_GAMEPAD_BUTTON_NORTH, "USER_CRUISE"},
        {SDL_GAMEPAD_BUTTON_DPAD_UP, "USER_REPAIR_SHIELD"},
        {SDL_GAMEPAD_BUTTON_DPAD_LEFT, "USER_REPAIR_HEALTH"},
        {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, "USER_TRACTOR_BEAM"},
        {SDL_GAMEPAD_BUTTON_DPAD_DOWN, "USER_LAUNCH_COUNTERMEASURES"},
        {SDL_GAMEPAD_BUTTON_BACK, "USER_NAV_MAP"},
        {SDL_GAMEPAD_BUTTON_START, "USER_PAUSE"},
    };
    for (auto const& Binding : Commands)
    {
        if (Pressed & Button(Binding.Id))
            Dispatch(Binding.Command);
    }
}

bool ClientGamepadFlightActive()
{
    return FlightActive;
}

bool ClientGamepadFireHeld()
{
    return FireHeld;
}

void ClientGamepadAimDirection(float& X, float& Y)
{
    X = Aim.X;
    Y = Aim.Y;
}

bool ClientGamepadAimPosition(int& X, int& Y)
{
    if (!ClientGamepadFlightActive() || G_RenderSurfaceWidth == 0 || G_RenderSurfaceHeight == 0)
        return false;
    X = static_cast<int>((Aim.X + 1.0f) * 0.5f * static_cast<float>(G_RenderSurfaceWidth - 1));
    Y = static_cast<int>((Aim.Y + 1.0f) * 0.5f * static_cast<float>(G_RenderSurfaceHeight - 1));
    return true;
}
