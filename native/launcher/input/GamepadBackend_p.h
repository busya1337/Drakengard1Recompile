#pragma once

#include "GamepadInput.h"
#include <QObject>

namespace drakengard {
class GamepadInput::Backend : public QObject {
public:
    explicit Backend(GamepadInput* input);
    ~Backend() override;
    bool connected() const;
    QString statusText() const;
    void setEnabled(bool enabled);
    void refresh();
private:
    struct Impl;
    Impl* impl_;
};
}
