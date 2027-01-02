#include "GamepadInput.h"
#include <QtTest>

using Mapper = drakengard::GamepadMapper;
using Action = Mapper::Action;
using RawMapper = drakengard::RawGamepadMapper;

class GamepadMapperTest : public QObject {
    Q_OBJECT
private slots:
    void edgesAndOneShot() {
        Mapper m; Mapper::State s; s.accept = true;
        QCOMPARE(m.update(s, 0), (std::vector<Action>{Action::Accept}));
        QVERIFY(m.update(s, 1000).empty());
        s.accept = false; m.update(s, 1100); s.accept = true;
        QCOMPARE(m.update(s, 1200), (std::vector<Action>{Action::Accept}));
    }
    void repeatAndRelease() {
        Mapper m; Mapper::State s; s.up = true;
        QCOMPARE(m.update(s, 10), (std::vector<Action>{Action::Up}));
        QVERIFY(m.update(s, 359).empty());
        QCOMPARE(m.update(s, 360), (std::vector<Action>{Action::Up}));
        QVERIFY(m.update(s, 469).empty());
        QCOMPARE(m.update(s, 470), (std::vector<Action>{Action::Up}));
        s.up = false; QVERIFY(m.update(s, 471).empty());
        s.up = true; QCOMPARE(m.update(s, 472), (std::vector<Action>{Action::Up}));
    }
    void stickAndCombinedDirections() {
        Mapper m; Mapper::State s; s.leftX = -0.5f;
        QVERIFY(m.update(s, 0).empty());
        s.leftX = -0.51f; QCOMPARE(m.update(s, 1), (std::vector<Action>{Action::Left}));
        s.left = true; QVERIFY(m.update(s, 2).empty());
        s.right = true; QVERIFY(m.update(s, 3).empty());
        s.leftX = 0; QVERIFY(m.update(s, 4).empty());
        s.right = false; QCOMPARE(m.update(s, 5), (std::vector<Action>{Action::Left}));
    }
    void inputConstructsDisconnected() {
        drakengard::GamepadInput input;
        QVERIFY(!input.statusText().isEmpty());
        input.refresh();
        QVERIFY(!input.statusText().isEmpty());
        QCOMPARE(input.connected(), input.statusText() == QStringLiteral("Геймпад подключён"));
    }
    void rawTokensAndEdges() {
        RawMapper m;
        RawMapper::State s;
        s.buttons[RawMapper::Cross] = true;
        s.axes = {-0.5f, 0.49f, 0.5f, 0.0f};
        s.triggers[0] = 0.5f;
        auto result = m.update(s);
        QCOMPARE(result.pressedTokens, (QStringList{"CROSS", "LX-", "RX+"}));
        QCOMPARE(result.newPresses, result.pressedTokens);
        QCOMPARE(result.axes[0], -0.5f);
        s.triggers[0] = 0.51f;
        result = m.update(s);
        QCOMPARE(result.pressedTokens, (QStringList{"CROSS", "L2", "LX-", "RX+"}));
        QCOMPARE(result.newPresses, (QStringList{"L2"}));
        QVERIFY(m.update(s).newPresses.empty());
        s.axes[0] = 0.0f;
        s.buttons[RawMapper::Cross] = false;
        result = m.update(s);
        QCOMPARE(result.newPresses, (QStringList{}));
        s.axes[0] = 0.6f;
        result = m.update(s);
        QCOMPARE(result.newPresses, (QStringList{"LX+"}));
    }
    void rawResetAndDisconnect() {
        RawMapper m;
        RawMapper::State s;
        s.buttons[RawMapper::Start] = true;
        QCOMPARE(m.update(s).newPresses, (QStringList{"START"}));
        m.reset();
        QCOMPARE(m.update(s).newPresses, (QStringList{"START"}));
        QCOMPARE(m.update({}).pressedTokens, (QStringList{}));
    }
    void linuxFaceButtonCodes() {
        RawMapper::Button button;
        QVERIFY(RawMapper::isXboxEvdevDriver(QStringLiteral("/sys/bus/usb/drivers/xpad")));
        QVERIFY(!RawMapper::isXboxEvdevDriver(QStringLiteral("/sys/bus/hid/drivers/hid-playstation")));
        QVERIFY(!RawMapper::isXboxEvdevDriver(QString{})); // Missing sysfs link defaults to standard layout.
        QVERIFY(RawMapper::mapLinuxFaceButton(0x133, true, button)); // xpad BTN_X / physical west
        QCOMPARE(button, RawMapper::Square);
        QVERIFY(RawMapper::mapLinuxFaceButton(0x134, true, button));
        QCOMPARE(button, RawMapper::Triangle);
        QVERIFY(RawMapper::mapLinuxFaceButton(0x133, false, button)); // standard/hid-playstation layout
        QCOMPARE(button, RawMapper::Triangle);
        QVERIFY(RawMapper::mapLinuxFaceButton(0x134, false, button));
        QCOMPARE(button, RawMapper::Square);
        RawMapper m;
        RawMapper::State state;
        state.buttons[button] = true;
        QCOMPARE(m.update(state).pressedTokens, (QStringList{"SQUARE"}));
        QVERIFY(!RawMapper::mapLinuxFaceButton(0x132, false, button));
    }
    void rawPressReleasePressAndDisconnect() {
        RawMapper m;
        RawMapper::State s;
        s.buttons[RawMapper::Cross] = true;
        QCOMPARE(m.update(s).newPresses, (QStringList{"CROSS"}));
        s.buttons[RawMapper::Cross] = false;
        QVERIFY(m.update(s).pressedTokens.isEmpty());
        s.buttons[RawMapper::Cross] = true;
        QCOMPARE(m.update(s).newPresses, (QStringList{"CROSS"}));
        const auto disconnected = m.update({});
        QVERIFY(disconnected.pressedTokens.isEmpty());
        QVERIFY((disconnected.axes == std::array<float, 4>{}));
        s.buttons[RawMapper::Cross] = true;
        QCOMPARE(m.update(s).newPresses, (QStringList{"CROSS"}));
    }
};

QTEST_GUILESS_MAIN(GamepadMapperTest)
#include "test_gamepad_mapper.moc"
