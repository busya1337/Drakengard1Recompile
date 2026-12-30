from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class InputDecouplingTests(unittest.TestCase):
    def compile_and_run(self, name, code, sources=()):
        compiler = shutil.which("g++") or shutil.which("c++")
        if not compiler:
            self.skipTest("g++ or c++ is required")
        with tempfile.TemporaryDirectory() as temp:
            src = Path(temp) / f"{name}.cpp"
            exe = Path(temp) / (f"{name}.exe" if os.name == "nt" else name)
            src.write_text(code, encoding="utf-8")
            built = subprocess.run(
                [compiler, "-std=c++20", "-pthread", "-Wall", "-Wextra",
                  "-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH", "-I",
                  str(ROOT / "native/runner"), "-I", str(ROOT / "native/controls"), str(src),
                 *(str(ROOT / path) for path in sources), "-o", str(exe)],
                capture_output=True, text=True, timeout=30)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=10)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)

    def test_frame_handoff_latest_frame_and_stalled_worker(self):
        self.compile_and_run("frame_handoff_test", r'''
#include "frame_handoff.h"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <thread>
using namespace std::chrono_literals;
int main() {
    using namespace drakengard;
    FrameHandoff h;
    int a = h.acquire(), b = h.acquire(), c = h.acquire();
    assert(a >= 0 && b >= 0 && c >= 0 && h.acquire() == -1);
    FrameInfo first{}; first.sequence = 1; first.textureId = 101;
    assert(!h.commit(a, first));
    FrameInfo latest{}; latest.sequence = 2; latest.textureId = 202;
    auto old = h.commit(b, latest);
    assert(old && *old == a && h.supersededCount() == 1);
    FrameHandoff::ReadyFrame ready{};
    assert(h.takeReady(ready) && ready.slot == b && ready.info.sequence == 2);
    assert(h.freeCount() == 1);
    FrameInfo next{}; next.sequence = 3;
    assert(!h.commit(c, next));
    assert(h.takeReady(ready) && ready.slot == c && ready.info.sequence == 3);
    h.finish(b, 77);
    FrameCompletion done{};
    assert(h.pollCompletion(done) && done.info.sequence == 2 && done.completedNs == 77);
    h.finish(c, 99);
    assert(h.pollCompletion(done) && done.info.sequence == 3 && done.completedNs == 99);
    assert(!h.pollCompletion(done));
    h.finish(b, 88); // Invalid state is ignored.
    assert(h.allFree() && h.freeCount() == FrameHandoff::SlotCount);

    FrameHandoff stalled;
    auto workerSlot = stalled.acquire();
    FrameInfo initial{}; initial.sequence = 10;
    stalled.commit(workerSlot, initial);
    std::thread worker([&] {
        FrameHandoff::ReadyFrame frame{};
        assert(stalled.waitTake(frame));
        std::this_thread::sleep_for(250ms);
        stalled.finish(frame.slot, 300);
    });
    std::this_thread::sleep_for(20ms);
    auto start = std::chrono::steady_clock::now(), last = start;
    auto maxGap = 0ms;
    for (uint64_t i = 0; i < 80; ++i) {
        auto slot = stalled.acquire();
        assert(slot >= 0);
        FrameInfo frame{}; frame.sequence = i + 11;
        stalled.commit(slot, frame);
        ++i; // Input-like work continues independently of presentation.
        auto now = std::chrono::steady_clock::now();
        maxGap = std::max(maxGap, std::chrono::duration_cast<std::chrono::milliseconds>(now-last));
        last = now;
    }
    auto producerElapsed = std::chrono::steady_clock::now() - start;
    worker.join();
    assert(producerElapsed < 200ms);
    assert(maxGap < 200ms);
    FrameHandoff waiting;
    std::thread sleeper([&] {
        FrameHandoff::ReadyFrame frame{};
        assert(!waiting.waitTake(frame));
    });
    waiting.requestStop();
    sleeper.join();
    assert(waiting.stopRequested());
}
''')

    def test_short_edges_cancel_disconnect_and_mouse(self):
        self.compile_and_run("game_input_edge_test", r'''
#include "game_input.h"
#include <cassert>
int main() {
    using namespace drakengard;
    VirtualPadInput input{}; input.connected = true;
    input.buttons = 0xfffe;
    gameInputPublish(0, input);
    input.buttons = 0xffff;
    gameInputPublish(0, input);
    gameInputAdvance(0);
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Held) == 0);
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Pressed) == 1);
    gameInputAdvance(0);
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Pressed) == 0);

    input.buttons = 0xfffd;
    gameInputPublish(0, input);
    input.cancelPending = true;
    input.buttons = 0xffff;
    gameInputPublish(0, input);
    gameInputAdvance(0);
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Pressed) == 0);
    input.cancelPending = false;
    input.buttons = 0xfffb;
    gameInputPublish(0, input);
    input.connected = false;
    gameInputPublish(0, input);
    gameInputAdvance(0);
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Pressed) == 0);

    // Both raw and canonical press edges survive a release before the next EE step.
    input = VirtualPadInput{}; input.connected = true; input.buttons = 0xbfff;
    gameInputPublish(0, input); // raw 0x4000 maps to canonical 0x10
    input.buttons = 0xffff;
    gameInputPublish(0, input);
    gameInputAdvance(0);
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Pressed) == 0x4000);
    assert(gameInputRead(GameInputView::Canonical, 0, GameInputSelector::Pressed) == 0x10);

    gameInputAccumulateMouse(1.25f, -2.5f);
    float dx{}, dy{};
    gameInputTakeMouse(dx, dy);
    assert(dx == 1.25f && dy == -2.5f);
    gameInputTakeMouse(dx, dy);
    assert(dx == 0 && dy == 0);
}
''', ("native/runner/game_input.cpp",))

    def test_capture_neutral_cancels_pending_press(self):
        self.compile_and_run("game_input_capture_cancel_test", r'''
#include "game_input.h"
#include <cassert>
int main() {
    using namespace drakengard;
    VirtualPadInput input{}; input.connected = true; input.buttons = 0xfffe;
    gameInputPublish(0, input); // A press is pending, but EE has not advanced.
    input.buttons = 0xffff; input.cancelPending = true;
    gameInputPublish(0, input); // Capture neutral must discard that pending edge.
    input.cancelPending = false;
    gameInputAdvance(0);
    assert(gameInputRead(GameInputView::Raw, 0, GameInputSelector::Pressed) == 0);
    assert(gameInputRead(GameInputView::Canonical, 0, GameInputSelector::Pressed) == 0);
}
''', ("native/runner/game_input.cpp",))

    def test_disconnect_and_focus_cancel_pending_raw_and_canonical_edges(self):
        self.compile_and_run("game_input_source_cancel_test", r'''
#include "ControlMapper.h"
#include "game_input.h"
#include "host_pad_input.h"
#include <cassert>
int main() {
    using namespace drakengard;
    auto profile=ControlSettings::defaultProfile("gamepad0");
    profile.buttons[14]=Binding{PadToken::SOUTH};
    bool previousConnected=false;
    RawInputState raw{}; raw.gamepadConnected=true; raw.padButtons[0]=true;
    assert(!hostFallbackPadDisconnected(true,true,previousConnected,raw.gamepadConnected));
    auto mapped=mapInput(profile,raw);
    VirtualPadInput input{}; input.connected=true; input.buttons=mapped.buttons;
    assert(input.buttons==0xbfff);
    gameInputPublish(0,input); // raw 0x4000 -> canonical 0x10

    raw.padButtons[0]=false; raw.gamepadConnected=false;
    mapped=mapInput(profile,raw);
    input.buttons=mapped.buttons;
    input.cancelPending=hostFallbackPadDisconnected(true,true,previousConnected,raw.gamepadConnected);
    assert(input.cancelPending);
    gameInputPublish(0,input);
    input.cancelPending=false;
    gameInputAdvance(0);
    assert(gameInputRead(GameInputView::Raw,0,GameInputSelector::Pressed)==0);
    assert(gameInputRead(GameInputView::Canonical,0,GameInputSelector::Pressed)==0);

    // A connected sample does not cancel; keyboard and unfocused polling reset the baseline.
    assert(!hostFallbackPadDisconnected(true,true,previousConnected,true));
    assert(!hostFallbackPadDisconnected(true,true,previousConnected,true));
    assert(hostFallbackPadDisconnected(true,true,previousConnected,false));
    assert(!hostFallbackPadDisconnected(false,true,previousConnected,false));
    assert(!hostFallbackPadDisconnected(true,true,previousConnected,false));
    assert(!hostFallbackPadDisconnected(true,false,previousConnected,false));
    assert(!hostFallbackPadDisconnected(true,true,previousConnected,false));
}
''', ("native/controls/ControlMapper.cpp", "native/controls/ControlSettings.cpp",
      "native/runner/game_input.cpp"))

    def test_pad_tap_survives_release_through_mapping_and_advance(self):
        self.compile_and_run("pad_tap_publication_test", r'''
#include "ControlMapper.h"
#include "game_input.h"
#include <cassert>
int main() {
    using namespace drakengard;
    auto profile=ControlSettings::defaultProfile("gamepad0");
    profile.buttons[14]=Binding{PadToken::SOUTH};
    RawInputState raw{}; raw.gamepadConnected=true; raw.padTapped[0]=true;
    auto mapped=mapInput(profile,raw);
    assert((mapped.buttons&(1u<<14))==0);
    VirtualPadInput sample{}; sample.connected=true; sample.buttons=mapped.buttons; sample.axes=mapped.axes;
    gameInputPublish(0,sample);
    sample.buttons=0xffff; sample.axes={127,127,127,127};
    gameInputPublish(0,sample);
    gameInputAdvance(0);
    assert(gameInputRead(GameInputView::Raw,0,GameInputSelector::Pressed)==(1u<<14));
}
''', ("native/controls/ControlMapper.cpp", "native/controls/ControlSettings.cpp", "native/runner/game_input.cpp"))

    def test_worker_mouse_recenter_and_analog_trigger_helpers(self):
        self.compile_and_run("host_input_math_test", r'''
#include "host_pad_input.h"
#include <cassert>
#include <cmath>
int main() {
    auto delta = hostMouseDelta(500, 400, 500, 400, 0, 0, false, false);
    assert(delta.resetAccumulation && delta.discard);

    delta = hostMouseDelta(510, 405, 500, 400, 500, 400, true, true);
    assert(!delta.discard && delta.x == 10 && delta.y == 5);

    delta = hostMouseDelta(500, 400, 500, 400, 510, 405, true, true);
    assert(delta.discard && delta.x == 0 && delta.y == 0); // GLFW recenter warp

    delta = hostMouseDelta(502, 400, 500, 400, 500, 400, true, true);
    assert(!delta.discard && delta.x == 2 && delta.y == 0);
    delta = hostMouseDelta(500, 400, 500, 400, 502, 400, true, true);
    assert(delta.discard && delta.x == 0 && delta.y == 0);

    // Focus/menu release clears the baseline; reactivation discards its first
    // absolute sample instead of carrying a stale delta across the transition.
    delta = hostMouseDelta(515, 400, 500, 400, 500, 400, false, false);
    assert(delta.resetAccumulation && delta.discard);
    delta = hostMouseDelta(520, 400, 500, 400, 515, 400, false, false);
    assert(delta.resetAccumulation && delta.discard);
    assert(hostMouseRelativeDiscardFirst(false, false, false)); // focus/menu reactivation
    assert(!hostMouseRelativeDiscardFirst(true, true, true));   // next fresh raw batch

    assert(hostAnalogTriggerFraction(-10, 0, 255) == 0);
    assert(hostAnalogTriggerFraction(255, 0, 255) == 1);
    assert(hostAnalogTriggerPressed(hostAnalogTriggerFraction(128, 0, 255)));
    assert(!hostAnalogTriggerPressed(hostAnalogTriggerFraction(127, 0, 255)));
    assert(hostAnalogTriggerFraction(50, 10, 10) == 0);

    HostTriggerState trigger;
    assert(!trigger.down());
    trigger.analogFraction=0.8f;
    assert(trigger.down());
    trigger.analogFraction=0;
    assert(!trigger.down());
    trigger.digitalDown=true;
    assert(trigger.down());
    trigger.analogFraction=0.9f;
    trigger.digitalDown=false;
    assert(trigger.down());
    trigger.clear(); // disconnect/reconnect clears both input sources
    assert(!trigger.down() && !trigger.digitalDown && trigger.analogFraction==0);
}
''')

    def test_wgl_presentation_syntax(self):
        compiler = shutil.which("x86_64-w64-mingw32-g++")
        if not compiler:
            self.skipTest("x86_64-w64-mingw32-g++ is required")
        checked = subprocess.run(
            [compiler, "-std=c++20", "-fsyntax-only", "-I", str(ROOT / "native/runner"),
             str(ROOT / "native/runner/window_presentation_wgl.cpp")],
            capture_output=True, text=True, timeout=60)
        self.assertEqual(checked.returncode, 0, checked.stdout + checked.stderr)


if __name__ == "__main__":
    unittest.main()
