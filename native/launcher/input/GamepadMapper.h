#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace drakengard {

class GamepadMapper {
public:
    enum class Action { Up, Down, Left, Right, Accept, Back, Start, Select };
    struct State {
        bool up{}, down{}, left{}, right{};
        float leftX{}, leftY{};
        bool accept{}, back{}, start{}, select{};
    };

    std::vector<Action> update(const State& state, std::uint64_t timeMs);
    void reset();

private:
    std::array<bool, 8> previous_{};
    std::array<std::uint64_t, 4> nextRepeat_{};
    std::array<bool, 4> repeating_{};
};

}
