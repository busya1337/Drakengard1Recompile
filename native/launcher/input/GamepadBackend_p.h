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
    QString sourceLabel() const;
    void setEnabled(bool enabled);
    void setTargetIndex(int index);
    int targetIndex() const;
    void refresh();
private:
    struct Impl;
    Impl* impl_;
};
}
