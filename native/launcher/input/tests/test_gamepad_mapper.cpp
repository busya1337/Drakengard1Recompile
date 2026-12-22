#include "GamepadInput.h"
#include <QtTest>

using Mapper = drakengard::GamepadMapper;
using Action = Mapper::Action;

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
};

QTEST_GUILESS_MAIN(GamepadMapperTest)
#include "test_gamepad_mapper.moc"
