#pragma once

#include <array>
#include <QStringList>

namespace drakengard {

class RawGamepadMapper {
public:
    enum Button { Cross, Circle, Triangle, Square, L1, R1, L2, R2, L3, R3, Start, Select,
                  DpadUp, DpadDown, DpadLeft, DpadRight, ButtonCount };
    struct State {
        std::array<bool, ButtonCount> buttons{};
        std::array<float, 4> axes{}; // LX, LY, RX, RY; down-positive Y
        std::array<float, 2> triggers{};
    };
    struct Result {
        QStringList pressedTokens;
        QStringList newPresses;
        std::array<float, 4> axes{};
        std::array<float, 2> triggers{};
    };
    static bool isXboxEvdevDriver(const QString& canonicalDriverPath);
    static bool mapLinuxFaceButton(unsigned evdevCode, bool xboxLayout, Button& button);
    Result update(const State& state);
    void reset();
private:
    QStringList previous_;
};

}
