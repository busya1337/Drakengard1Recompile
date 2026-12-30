#include "GamepadInput.h"
#include "GamepadBackend_p.h"

namespace drakengard {

GamepadInput::GamepadInput(QObject* parent) : QObject(parent), backend_(new Backend(this)) {}
GamepadInput::~GamepadInput() = default;
bool GamepadInput::connected() const { return backend_->connected(); }
QString GamepadInput::statusText() const { return backend_->statusText(); }
QString GamepadInput::sourceLabel() const { return backend_->sourceLabel(); }
QStringList GamepadInput::pressedTokens() const { return raw_.pressedTokens; }
float GamepadInput::leftX() const { return raw_.axes[0]; }
float GamepadInput::leftY() const { return raw_.axes[1]; }
float GamepadInput::rightX() const { return raw_.axes[2]; }
float GamepadInput::rightY() const { return raw_.axes[3]; }
float GamepadInput::leftTrigger() const { return raw_.triggers[0]; }
float GamepadInput::rightTrigger() const { return raw_.triggers[1]; }
void GamepadInput::setEnabled(bool enabled) {
    enabled_ = enabled;
    backend_->setEnabled(enabled);
    if (!enabled) applyRawState({});
}
bool GamepadInput::isEnabled() const { return enabled_; }
void GamepadInput::setTargetIndex(int index) { backend_->setTargetIndex(index); }
int GamepadInput::targetIndex() const { return backend_->targetIndex(); }
void GamepadInput::refresh() { backend_->refresh(); }
void GamepadInput::applyRawState(const RawGamepadMapper::State& state) {
    const auto result = enabled_ ? rawMapper_.update(state) : (rawMapper_.reset(), RawGamepadMapper::Result{});
    if (result.pressedTokens == raw_.pressedTokens && result.axes == raw_.axes && result.triggers == raw_.triggers) return;
    raw_ = result;
    for (const auto& token : result.newPresses) emit rawButtonPressed(token);
    emit rawStateChanged();
}

}
