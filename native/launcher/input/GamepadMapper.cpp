#include "GamepadMapper.h"

#include <cmath>

namespace drakengard {

std::vector<GamepadMapper::Action> GamepadMapper::update(const State& state, std::uint64_t now)
{
    const bool xLeft = state.leftX < -0.5f;
    const bool xRight = state.leftX > 0.5f;
    const bool yUp = state.leftY < -0.5f;
    const bool yDown = state.leftY > 0.5f;
    const std::array<bool, 8> held{
        (state.up || yUp) && !(state.down || yDown),
        (state.down || yDown) && !(state.up || yUp),
        (state.left || xLeft) && !(state.right || xRight),
        (state.right || xRight) && !(state.left || xLeft),
        state.accept, state.back, state.start, state.select
    };
    constexpr std::array<Action, 8> actions{Action::Up, Action::Down, Action::Left, Action::Right,
                                             Action::Accept, Action::Back, Action::Start, Action::Select};
    std::vector<Action> result;
    for (std::size_t i = 0; i < held.size(); ++i) {
        if (i < 4) {
            if (held[i] && !previous_[i]) {
                result.push_back(actions[i]);
                repeating_[i] = true;
                nextRepeat_[i] = now + 350;
            } else if (held[i] && repeating_[i] && now >= nextRepeat_[i]) {
                result.push_back(actions[i]);
                nextRepeat_[i] = now + 110;
            } else if (!held[i]) {
                repeating_[i] = false;
            }
        } else if (held[i] && !previous_[i]) {
            result.push_back(actions[i]);
        }
    }
    previous_ = held;
    return result;
}

void GamepadMapper::reset()
{
    previous_.fill(false);
    repeating_.fill(false);
    nextRepeat_.fill(0);
}

}
