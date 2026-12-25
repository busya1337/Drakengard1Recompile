#pragma once
#include <cstdint>
#include <string>
void configureHostPadControls(const std::string& controlsIniPath);
void pollVirtualPadInput();
void pollDirectMouseCapture();
void releaseDirectMouseCapture();
bool configureHostPadWindow();
bool hostPadWindowRunsAlways();
bool hostPadWindowHiddenRequested();
bool hostPadWindowIsHidden();
void finishHostPadWindowConfiguration();
uint16_t pollHostArrowInput(bool focused);
