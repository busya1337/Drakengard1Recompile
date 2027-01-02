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
#include <array>
#include <cstring>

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
    RawGamepadMapper::State raw;
    input_absinfo rxInfo{}, ryInfo{}, zInfo{}, rzInfo{};
    bool hasRX = false, hasRY = false, hasZ = false, hasRZ = false;
    std::array<bool, 4> keyDpad{};
    int hatX = 0, hatY = 0;
    std::array<unsigned char, sizeof(input_event) * 33> pending{};
    std::size_t pendingSize = 0;
    QString status = QStringLiteral("Геймпад не найден");
    bool denied = false, enabled = true;
    bool xboxLayout = false;
    int target = 0;
    qint64 nextScanMs = 0;
    explicit Impl(GamepadInput* o) : owner(o) {}
    void close() {
        if (notifier) { notifier->setEnabled(false); notifier->deleteLater(); notifier = nullptr; }
        if (fd >= 0) ::close(fd);
        fd = -1;
        state = {};
        raw = {};
        keyDpad.fill(false);
        hatX = hatY = 0;
        pendingSize = 0;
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
        const auto eventName = QFileInfo(path).fileName();
        const auto driverPath = QFileInfo(QStringLiteral("/sys/class/input/") + eventName +
                                          QStringLiteral("/device/device/driver")).canonicalFilePath();
        xboxLayout = RawGamepadMapper::isXboxEvdevDriver(driverPath);
        hasX = ioctl(fd, EVIOCGABS(ABS_X), &xInfo) == 0;
        hasY = ioctl(fd, EVIOCGABS(ABS_Y), &yInfo) == 0;
        hasRX = ioctl(fd, EVIOCGABS(ABS_RX), &rxInfo) == 0;
        hasRY = ioctl(fd, EVIOCGABS(ABS_RY), &ryInfo) == 0;
        hasZ = ioctl(fd, EVIOCGABS(ABS_Z), &zInfo) == 0;
        hasRZ = ioctl(fd, EVIOCGABS(ABS_RZ), &rzInfo) == 0;
        notifier = new QSocketNotifier(fd, QSocketNotifier::Read, &timer);
        QObject::connect(notifier, &QSocketNotifier::activated, &timer, [this] { readEvents(); });
        return true;
    }
    void button(unsigned code, bool down) {
        RawGamepadMapper::Button face;
        if (RawGamepadMapper::mapLinuxFaceButton(code, xboxLayout, face)) {
            raw.buttons[face] = down;
        } else switch (code) {
        case BTN_TL: raw.buttons[RawGamepadMapper::L1] = down; break;
        case BTN_TR: raw.buttons[RawGamepadMapper::R1] = down; break;
        case BTN_TL2: raw.buttons[RawGamepadMapper::L2] = down; break;
        case BTN_TR2: raw.buttons[RawGamepadMapper::R2] = down; break;
        case BTN_THUMBL: raw.buttons[RawGamepadMapper::L3] = down; break;
        case BTN_THUMBR: raw.buttons[RawGamepadMapper::R3] = down; break;
        case BTN_START: raw.buttons[RawGamepadMapper::Start] = down; break;
        case BTN_SELECT: case BTN_BACK: raw.buttons[RawGamepadMapper::Select] = down; break;
        case BTN_DPAD_UP: keyDpad[0] = down; break;
        case BTN_DPAD_DOWN: keyDpad[1] = down; break;
        case BTN_DPAD_LEFT: keyDpad[2] = down; break;
        case BTN_DPAD_RIGHT: keyDpad[3] = down; break;
        default: break;
        }
        updateDpad();
        state.accept = raw.buttons[RawGamepadMapper::Cross];
        state.back = raw.buttons[RawGamepadMapper::Circle];
        state.start = raw.buttons[RawGamepadMapper::Start];
        state.select = raw.buttons[RawGamepadMapper::Select];
        state.up = raw.buttons[RawGamepadMapper::DpadUp];
        state.down = raw.buttons[RawGamepadMapper::DpadDown];
        state.left = raw.buttons[RawGamepadMapper::DpadLeft];
        state.right = raw.buttons[RawGamepadMapper::DpadRight];
    }
    static float normalized(int value, const input_absinfo& info) {
        return info.maximum > info.minimum
            ? std::clamp(2.0f * (value - info.minimum) / (info.maximum - info.minimum) - 1.0f, -1.0f, 1.0f) : 0.0f;
    }
    static float triggerValue(int value, const input_absinfo& info) {
        return info.maximum > info.minimum
            ? std::clamp(float(value - info.minimum) / (info.maximum - info.minimum), 0.0f, 1.0f) : 0.0f;
    }
    void updateDpad() {
        state.up = raw.buttons[RawGamepadMapper::DpadUp] = keyDpad[0] || hatY < 0;
        state.down = raw.buttons[RawGamepadMapper::DpadDown] = keyDpad[1] || hatY > 0;
        state.left = raw.buttons[RawGamepadMapper::DpadLeft] = keyDpad[2] || hatX < 0;
        state.right = raw.buttons[RawGamepadMapper::DpadRight] = keyDpad[3] || hatX > 0;
    }
    void readEvents() {
        for (;;) {
            const auto n = ::read(fd, pending.data() + pendingSize, pending.size() - pendingSize);
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
            if (n <= 0) {
                close();
                owner->applyRawState({});
                const QString next = QStringLiteral("Геймпад не найден");
                if (status != next) { status = next; emit owner->statusChanged(); }
                break;
            }
            pendingSize += static_cast<std::size_t>(n);
            const std::size_t count = pendingSize / sizeof(input_event);
            for (std::size_t i = 0; i < count; ++i) {
                input_event e;
                std::memcpy(&e, pending.data() + i * sizeof(input_event), sizeof(e));
                if (e.type == EV_KEY) button(e.code, e.value != 0);
                else if (e.type == EV_ABS) {
                    if (e.code == ABS_X && hasX) state.leftX = raw.axes[0] = normalized(e.value, xInfo);
                    if (e.code == ABS_Y && hasY) state.leftY = raw.axes[1] = normalized(e.value, yInfo);
                    if (e.code == ABS_RX && hasRX) raw.axes[2] = normalized(e.value, rxInfo);
                    if (e.code == ABS_RY && hasRY) raw.axes[3] = normalized(e.value, ryInfo);
                    if (e.code == ABS_Z && hasZ) raw.triggers[0] = triggerValue(e.value, zInfo);
                    if (e.code == ABS_RZ && hasRZ) raw.triggers[1] = triggerValue(e.value, rzInfo);
                    if (e.code == ABS_HAT0X) {
                        hatX = e.value;
                        updateDpad();
                    }
                    if (e.code == ABS_HAT0Y) {
                        hatY = e.value;
                        updateDpad();
                    }
                } else if (e.type == EV_SYN && e.code == SYN_REPORT) {
                    owner->applyRawState(raw);
                }
            }
            pendingSize -= count * sizeof(input_event);
            if (pendingSize) std::memmove(pending.data(), pending.data() + count * sizeof(input_event), pendingSize);
        }
    }
    void scan(bool force = false) {
        if (fd >= 0) return;
        if (!force && clock.elapsed() < nextScanMs) return;
        nextScanMs = clock.elapsed() + 1000;
        denied = false;
        int gamepad = 0;
        for (const auto& file : QDir("/dev/input").entryList({"event*"}, QDir::System | QDir::Files, QDir::Name)) {
            if (!openDevice("/dev/input/" + file)) continue;
            if (gamepad++ == target) break;
            close();
        }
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
QString GamepadInput::Backend::sourceLabel() const { return QStringLiteral("Геймпад %1").arg(impl_->target + 1); }
void GamepadInput::Backend::setEnabled(bool v) { impl_->enabled = v; if (!v) impl_->mapper.reset(); }
int GamepadInput::Backend::targetIndex() const { return impl_->target; }
void GamepadInput::Backend::setTargetIndex(int index) {
    if (impl_->target == index) return;
    impl_->target = index;
    impl_->close();
    impl_->owner->applyRawState({});
    impl_->nextScanMs = 0;
    impl_->scan(true);
    emit impl_->owner->statusChanged();
}
void GamepadInput::Backend::refresh() { impl_->scan(true); }
}
