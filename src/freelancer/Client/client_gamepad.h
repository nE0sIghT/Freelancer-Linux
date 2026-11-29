#pragma once

#ifdef __linux__
void ClientGamepadUpdate(float DeltaSeconds);
void ClientGamepadUseKeyboardMouse();
bool ClientGamepadFlightActive();
bool ClientGamepadFireHeld();
void ClientGamepadAimDirection(float& X, float& Y);
bool ClientGamepadAimPosition(int& X, int& Y);
#endif
