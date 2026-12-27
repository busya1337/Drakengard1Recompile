#pragma once
#include <cstdint>
#include <string>
#include "ControlSettings.h"
void applyHostPadControls(const drakengard::ControlSettings& controls);
void pollVirtualPadInput();
void pollDirectMouseCapture();
void releaseDirectMouseCapture();
bool configureHostPadWindow();
bool hostPadWindowRunsAlways();
bool hostPadWindowHiddenRequested();
bool hostPadWindowIsHidden();
void finishHostPadWindowConfiguration();
void restoreHostPadExitKey();
uint16_t pollHostArrowInput(bool focused);
namespace drakengard {
ControlKey hostControlKeyFromRaylibKey(int key);
bool hostControlKeyBound(ControlKey key);
}
