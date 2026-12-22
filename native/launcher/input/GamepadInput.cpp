#include "GamepadInput.h"
#include "GamepadBackend_p.h"

namespace drakengard {

GamepadInput::GamepadInput(QObject* parent) : QObject(parent), backend_(new Backend(this)) {}
GamepadInput::~GamepadInput() = default;
bool GamepadInput::connected() const { return backend_->connected(); }
QString GamepadInput::statusText() const { return backend_->statusText(); }
void GamepadInput::setEnabled(bool enabled) { enabled_ = enabled; backend_->setEnabled(enabled); }
bool GamepadInput::isEnabled() const { return enabled_; }
void GamepadInput::refresh() { backend_->refresh(); }

}
