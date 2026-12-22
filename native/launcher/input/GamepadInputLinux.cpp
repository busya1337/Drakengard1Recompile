#include "GamepadBackend_p.h"

#include <QDir>
#include <QFileInfo>
#include <QSocketNotifier>
#include <QTimer>
#include <QElapsedTimer>
#include <linux/input.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <cerrno>
#include <algorithm>

namespace drakengard {
struct GamepadInput::Backend::Impl {
    GamepadInput* owner;
    QTimer timer;
    QElapsedTimer clock;
    int fd = -1;
    input_absinfo xInfo{}, yInfo{};
    bool hasX = false, hasY = false;
    QSocketNotifier* notifier = nullptr;
    GamepadMapper mapper;
    GamepadMapper::State state;
    QString status = QStringLiteral("Геймпад не найден");
    bool denied = false, enabled = true;
    qint64 nextScanMs = 0;
    explicit Impl(GamepadInput* o) : owner(o) {}
    void close() {
        if (notifier) { notifier->setEnabled(false); notifier->deleteLater(); notifier = nullptr; }
        if (fd >= 0) ::close(fd);
        fd = -1;
        state = {};
        mapper.reset();
    }
    bool openDevice(const QString& path) {
        const int candidate = ::open(path.toLocal8Bit().constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (candidate < 0) { if (errno == EACCES || errno == EPERM) denied = true; return false; }
        unsigned long keys[(KEY_MAX + 8 * sizeof(long)) / (8 * sizeof(long))]{};
        unsigned long abs[(ABS_MAX + 8 * sizeof(long)) / (8 * sizeof(long))]{};
        ioctl(candidate, EVIOCGBIT(EV_KEY, sizeof(keys)), keys);
        ioctl(candidate, EVIOCGBIT(EV_ABS, sizeof(abs)), abs);
        bool gamepadButton = false;
        for (unsigned code = BTN_GAMEPAD; code <= BTN_THUMBR; ++code)
            gamepadButton |= keys[code / (8*sizeof(long))] & (1UL << (code % (8*sizeof(long))));
        const auto hasAbs = [&abs](unsigned code) {
            return (abs[code / (8*sizeof(long))] & (1UL << (code % (8*sizeof(long))))) != 0;
        };
        const auto hasKey = [&keys](unsigned code) {
            return (keys[code / (8*sizeof(long))] & (1UL << (code % (8*sizeof(long))))) != 0;
        };
        const bool stick = hasAbs(ABS_X) && hasAbs(ABS_Y);
        const bool dpad = hasKey(BTN_DPAD_UP) || hasKey(BTN_DPAD_DOWN) ||
                          hasKey(BTN_DPAD_LEFT) || hasKey(BTN_DPAD_RIGHT);
        const bool hat = hasAbs(ABS_HAT0X) && hasAbs(ABS_HAT0Y);
        if (!gamepadButton || !(stick || dpad || hat)) { ::close(candidate); return false; }
        fd = candidate;
        hasX = ioctl(fd, EVIOCGABS(ABS_X), &xInfo) == 0;
        hasY = ioctl(fd, EVIOCGABS(ABS_Y), &yInfo) == 0;
        notifier = new QSocketNotifier(fd, QSocketNotifier::Read, &timer);
        QObject::connect(notifier, &QSocketNotifier::activated, &timer, [this] { readEvents(); });
        return true;
    }
    void button(unsigned code, bool down) {
        switch (code) {
        case BTN_SOUTH: state.accept = down; break;
        case BTN_EAST: state.back = down; break;
        case BTN_START: state.start = down; break;
        case BTN_SELECT: case BTN_BACK: state.select = down; break;
        case BTN_DPAD_UP: state.up = down; break; case BTN_DPAD_DOWN: state.down = down; break;
        case BTN_DPAD_LEFT: state.left = down; break; case BTN_DPAD_RIGHT: state.right = down; break;
        default: break;
        }
    }
    void readEvents() {
        input_event events[32];
        for (;;) {
            const auto n = ::read(fd, events, sizeof(events));
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
            if (n <= 0) {
                close();
                const QString next = QStringLiteral("Геймпад не найден");
                if (status != next) { status = next; emit owner->statusChanged(); }
                break;
            }
            for (int i = 0; i < n / sizeof(input_event); ++i) {
                const auto& e = events[i];
                if (e.type == EV_KEY) button(e.code, e.value != 0);
                else if (e.type == EV_ABS) {
                    if (e.code == ABS_X && hasX && xInfo.maximum > xInfo.minimum)
                        state.leftX = std::clamp(2.0f * (e.value - xInfo.minimum) / (xInfo.maximum - xInfo.minimum) - 1.0f, -1.0f, 1.0f);
                    if (e.code == ABS_Y && hasY && yInfo.maximum > yInfo.minimum)
                        state.leftY = std::clamp(2.0f * (e.value - yInfo.minimum) / (yInfo.maximum - yInfo.minimum) - 1.0f, -1.0f, 1.0f);
                    if (e.code == ABS_HAT0X) { state.left = e.value < 0; state.right = e.value > 0; }
                    if (e.code == ABS_HAT0Y) { state.up = e.value < 0; state.down = e.value > 0; }
                }
            }
        }
    }
    void scan(bool force = false) {
        if (fd >= 0) return;
        if (!force && clock.elapsed() < nextScanMs) return;
        nextScanMs = clock.elapsed() + 1000;
        denied = false;
        for (const auto& file : QDir("/dev/input").entryList({"event*"}, QDir::System | QDir::Files, QDir::Name))
            if (openDevice("/dev/input/" + file)) break;
        const QString next = fd >= 0 ? QStringLiteral("Геймпад подключён") :
                             denied ? QStringLiteral("Нет доступа к устройствам ввода") : QStringLiteral("Геймпад не найден");
        if (next != status) { status = next; emit owner->statusChanged(); }
    }
    void tick() {
        if (fd < 0) scan();
        if (fd >= 0 && enabled) for (auto action : mapper.update(state, clock.elapsed()))
            emit owner->actionTriggered(static_cast<GamepadInput::Action>(action));
    }
};

GamepadInput::Backend::Backend(GamepadInput* input) : QObject(input), impl_(new Impl(input)) {
    impl_->timer.setInterval(16);
    impl_->clock.start();
    QObject::connect(&impl_->timer, &QTimer::timeout, &impl_->timer, [this] { impl_->tick(); });
    impl_->timer.start();
    impl_->scan(true);
}
GamepadInput::Backend::~Backend() { impl_->close(); delete impl_; }
bool GamepadInput::Backend::connected() const { return impl_->fd >= 0; }
QString GamepadInput::Backend::statusText() const { return impl_->status; }
void GamepadInput::Backend::setEnabled(bool v) { impl_->enabled = v; if (!v) impl_->mapper.reset(); }
void GamepadInput::Backend::refresh() { impl_->scan(true); }
}
