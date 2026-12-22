#include "GamepadBackend_p.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <Xinput.h>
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
    explicit Impl(GamepadInput* o) : owner(o) {
        library = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!library) library = LoadLibraryExW(L"xinput1_3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (library) getState = reinterpret_cast<GetState>(GetProcAddress(library, "XInputGetState"));
    }
    ~Impl() { if (library) FreeLibrary(library); }
    void poll() {
        XINPUT_STATE raw{};
        const bool found = getState && getState(0, &raw) == ERROR_SUCCESS;
        if (found != connected) {
            connected = found;
            status = found ? QStringLiteral("Геймпад подключён") : QStringLiteral("Геймпад не найден");
            mapper.reset();
            emit owner->statusChanged();
        }
        if (!found || !enabled) return;
        const auto b = raw.Gamepad.wButtons;
        GamepadMapper::State s;
        s.up=b&XINPUT_GAMEPAD_DPAD_UP; s.down=b&XINPUT_GAMEPAD_DPAD_DOWN;
        s.left=b&XINPUT_GAMEPAD_DPAD_LEFT; s.right=b&XINPUT_GAMEPAD_DPAD_RIGHT;
        s.accept=b&XINPUT_GAMEPAD_A; s.back=b&XINPUT_GAMEPAD_B;
        s.start=b&XINPUT_GAMEPAD_START; s.select=b&XINPUT_GAMEPAD_BACK;
        s.leftX=raw.Gamepad.sThumbLX/32767.0f; s.leftY=-raw.Gamepad.sThumbLY/32767.0f;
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
void GamepadInput::Backend::setEnabled(bool v) { impl_->enabled=v; if (!v) impl_->mapper.reset(); }
void GamepadInput::Backend::refresh() { impl_->poll(); }
}
