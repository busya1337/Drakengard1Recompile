#include "GamepadBackend_p.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <xinput.h>
#include <QTimer>
#include <QElapsedTimer>

#ifndef LOAD_LIBRARY_SEARCH_SYSTEM32
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800
#endif

namespace drakengard {
struct GamepadInput::Backend::Impl {
    GamepadInput* owner;
    HMODULE library = nullptr;
    using GetState = DWORD (WINAPI*)(DWORD, XINPUT_STATE*);
    GetState getState = nullptr;
    QTimer timer;
    QElapsedTimer clock;
    GamepadMapper mapper;
    QString status = QStringLiteral("Геймпад не найден");
    bool connected = false, enabled = true;
    int target = 0;
    explicit Impl(GamepadInput* o) : owner(o) {
        library = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!library) library = LoadLibraryExW(L"xinput1_3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (library) getState = reinterpret_cast<GetState>(GetProcAddress(library, "XInputGetState"));
    }
    ~Impl() { if (library) FreeLibrary(library); }
    void poll() {
        XINPUT_STATE raw{};
        const bool found = target >= 0 && target < 4 && getState && getState(static_cast<DWORD>(target), &raw) == ERROR_SUCCESS;
        if (found != connected) {
            connected = found;
            status = found ? QStringLiteral("Геймпад подключён") : QStringLiteral("Геймпад не найден");
            mapper.reset();
            if (!found) owner->applyRawState({});
            emit owner->statusChanged();
        }
        if (!found || !enabled) {
            if (found) owner->applyRawState({});
            return;
        }
        const auto b = raw.Gamepad.wButtons;
        GamepadMapper::State s;
        s.up=b&XINPUT_GAMEPAD_DPAD_UP; s.down=b&XINPUT_GAMEPAD_DPAD_DOWN;
        s.left=b&XINPUT_GAMEPAD_DPAD_LEFT; s.right=b&XINPUT_GAMEPAD_DPAD_RIGHT;
        s.accept=b&XINPUT_GAMEPAD_A; s.back=b&XINPUT_GAMEPAD_B;
        s.start=b&XINPUT_GAMEPAD_START; s.select=b&XINPUT_GAMEPAD_BACK;
        RawGamepadMapper::State buttons;
        buttons.buttons[RawGamepadMapper::Cross] = b & XINPUT_GAMEPAD_A;
        buttons.buttons[RawGamepadMapper::Circle] = b & XINPUT_GAMEPAD_B;
        buttons.buttons[RawGamepadMapper::Triangle] = b & XINPUT_GAMEPAD_Y;
        buttons.buttons[RawGamepadMapper::Square] = b & XINPUT_GAMEPAD_X;
        buttons.buttons[RawGamepadMapper::L1] = b & XINPUT_GAMEPAD_LEFT_SHOULDER;
        buttons.buttons[RawGamepadMapper::R1] = b & XINPUT_GAMEPAD_RIGHT_SHOULDER;
        buttons.buttons[RawGamepadMapper::L3] = b & XINPUT_GAMEPAD_LEFT_THUMB;
        buttons.buttons[RawGamepadMapper::R3] = b & XINPUT_GAMEPAD_RIGHT_THUMB;
        buttons.buttons[RawGamepadMapper::Start] = b & XINPUT_GAMEPAD_START;
        buttons.buttons[RawGamepadMapper::Select] = b & XINPUT_GAMEPAD_BACK;
        buttons.buttons[RawGamepadMapper::DpadUp] = b & XINPUT_GAMEPAD_DPAD_UP;
        buttons.buttons[RawGamepadMapper::DpadDown] = b & XINPUT_GAMEPAD_DPAD_DOWN;
        buttons.buttons[RawGamepadMapper::DpadLeft] = b & XINPUT_GAMEPAD_DPAD_LEFT;
        buttons.buttons[RawGamepadMapper::DpadRight] = b & XINPUT_GAMEPAD_DPAD_RIGHT;
        buttons.triggers = {raw.Gamepad.bLeftTrigger / 255.0f, raw.Gamepad.bRightTrigger / 255.0f};
        buttons.axes = {raw.Gamepad.sThumbLX / 32767.0f, -raw.Gamepad.sThumbLY / 32767.0f,
                        raw.Gamepad.sThumbRX / 32767.0f, -raw.Gamepad.sThumbRY / 32767.0f};
        s.leftX = buttons.axes[0]; s.leftY = buttons.axes[1];
        owner->applyRawState(buttons);
        for (auto action : mapper.update(s, clock.elapsed()))
            emit owner->actionTriggered(static_cast<GamepadInput::Action>(action));
    }
};

GamepadInput::Backend::Backend(GamepadInput* input) : QObject(input), impl_(new Impl(input)) {
    impl_->timer.setInterval(16);
    impl_->clock.start();
    QObject::connect(&impl_->timer, &QTimer::timeout, &impl_->timer, [this] { impl_->poll(); });
    impl_->timer.start();
}
GamepadInput::Backend::~Backend() { delete impl_; }
bool GamepadInput::Backend::connected() const { return impl_->connected; }
QString GamepadInput::Backend::statusText() const { return impl_->status; }
QString GamepadInput::Backend::sourceLabel() const { return QStringLiteral("Геймпад %1").arg(impl_->target + 1); }
void GamepadInput::Backend::setEnabled(bool v) { impl_->enabled=v; if (!v) impl_->mapper.reset(); }
int GamepadInput::Backend::targetIndex() const { return impl_->target; }
void GamepadInput::Backend::setTargetIndex(int index) {
    if (impl_->target == index) return;
    impl_->target = index;
    impl_->connected = false;
    impl_->mapper.reset();
    impl_->owner->applyRawState({});
    impl_->poll();
    emit impl_->owner->statusChanged();
}
void GamepadInput::Backend::refresh() { impl_->poll(); }
}
