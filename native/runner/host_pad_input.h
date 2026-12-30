#pragma once
#include <cstdint>
#include <array>
#include <cstddef>
#include <algorithm>
#include <cmath>
#include <string>
#include "ControlSettings.h"

struct HostPlatformSample {
    bool focused{};
    std::array<bool, static_cast<std::size_t>(drakengard::ControlKey::Count)> keyDown{};
    std::array<bool, static_cast<std::size_t>(drakengard::ControlKey::Count)> keyPressedEdges{};
    bool gamepadConnected{};
    std::array<bool, 16> padButtons{};
    std::array<bool, 16> padPressedEdges{};
    std::array<float, 4> padAxes{};
    bool mouseValid{};
    float mouseX{}, mouseY{};
    float mouseCenterX{}, mouseCenterY{};
    bool mouseRelativeValid{};
    float mouseRelDx{}, mouseRelDy{};
    bool mouseLeft{};
    float mouseWheel{};
};

struct HostMouseDelta {
    float x{}, y{};
    bool resetAccumulation{}, discard{};
};

inline HostMouseDelta hostMouseDelta(float x, float y, float centerX, float centerY,
                                     float previousX, float previousY,
                                     bool wasActive, bool hadSample) {
    if (!wasActive || !hadSample) return {0, 0, true, true};
    const auto nearCenter=[](float px,float py,float cx,float cy) {
        return px==cx && py==cy;
    };
    if (nearCenter(x,y,centerX,centerY) &&
        !nearCenter(previousX,previousY,centerX,centerY)) return {0,0,false,true};
    const float dx=x-previousX,dy=y-previousY;
    if (std::abs(dx)>100.f || std::abs(dy)>100.f) return {0,0,false,true};
    return {dx,dy,false,false};
}

inline float hostAnalogTriggerFraction(int value,int minimum,int maximum) {
    return maximum>minimum
        ? std::clamp(float(value-minimum)/float(maximum-minimum),0.f,1.f) : 0.f;
}

inline bool hostAnalogTriggerPressed(float fraction) { return fraction>0.5f; }

inline bool hostMouseRelativeDiscardFirst(bool wasActive,bool hadSample,bool previousRelative) {
    return !wasActive || !hadSample || !previousRelative;
}

inline bool hostFallbackPadDisconnected(bool gamepadProfile, bool focused,
                                        bool& previousConnected, bool connected) {
    if (!gamepadProfile || !focused) {
        previousConnected=false;
        return false;
    }
    const bool disconnected=previousConnected && !connected;
    previousConnected=connected;
    return disconnected;
}

struct HostTriggerState {
    bool digitalDown{};
    float analogFraction{};
    bool down() const { return digitalDown || hostAnalogTriggerPressed(analogFraction); }
    void clear() { digitalDown=false; analogFraction=0.f; }
};

void startHostInputThread();
void stopHostInputThread();
bool hostInputThreadActive();
void hostPlatformInputSetWindow(void* raylibWindowHandle);
bool hostPlatformInputOpen();
void hostPlatformInputClose();
bool hostPlatformInputSample(int gamepadIndex, HostPlatformSample& out);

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
