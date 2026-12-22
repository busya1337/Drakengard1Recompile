#pragma once

#include "GamepadMapper.h"

#include <QObject>
#include <QString>

namespace drakengard {

class GamepadInput : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool connected READ connected NOTIFY statusChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusChanged)
public:
    using Action = GamepadMapper::Action;
    Q_ENUM(Action)
    explicit GamepadInput(QObject* parent = nullptr);
    ~GamepadInput() override;
    bool connected() const;
    QString statusText() const;
    void setEnabled(bool enabled);
    bool isEnabled() const;
    Q_INVOKABLE void refresh();
signals:
    void actionTriggered(drakengard::GamepadInput::Action action);
    void statusChanged();
private:
    class Backend;
    Backend* backend_;
    bool enabled_ = true;
};

}
