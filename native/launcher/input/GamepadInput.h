#pragma once

#include "GamepadMapper.h"
#include "RawGamepadMapper.h"

#include <QObject>
#include <QString>
#include <QStringList>

namespace drakengard {

class GamepadInput : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool connected READ connected NOTIFY statusChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusChanged)
    Q_PROPERTY(QString sourceLabel READ sourceLabel NOTIFY statusChanged)
    Q_PROPERTY(QStringList pressedTokens READ pressedTokens NOTIFY rawStateChanged)
    Q_PROPERTY(float leftX READ leftX NOTIFY rawStateChanged)
    Q_PROPERTY(float leftY READ leftY NOTIFY rawStateChanged)
    Q_PROPERTY(float rightX READ rightX NOTIFY rawStateChanged)
    Q_PROPERTY(float rightY READ rightY NOTIFY rawStateChanged)
    Q_PROPERTY(float leftTrigger READ leftTrigger NOTIFY rawStateChanged)
    Q_PROPERTY(float rightTrigger READ rightTrigger NOTIFY rawStateChanged)
public:
    using Action = GamepadMapper::Action;
    explicit GamepadInput(QObject* parent = nullptr);
    ~GamepadInput() override;
    bool connected() const;
    QString statusText() const;
    QString sourceLabel() const;
    QStringList pressedTokens() const;
    float leftX() const;
    float leftY() const;
    float rightX() const;
    float rightY() const;
    float leftTrigger() const;
    float rightTrigger() const;
    void setEnabled(bool enabled);
    bool isEnabled() const;
    void setTargetIndex(int index);
    int targetIndex() const;
    Q_INVOKABLE void refresh();
signals:
    void actionTriggered(drakengard::GamepadInput::Action action);
    void statusChanged();
    void rawButtonPressed(QString token);
    void rawStateChanged();
private:
    void applyRawState(const RawGamepadMapper::State& state);
    class Backend;
    Backend* backend_;
    bool enabled_ = true;
    RawGamepadMapper::Result raw_;
    RawGamepadMapper rawMapper_;
};

}
