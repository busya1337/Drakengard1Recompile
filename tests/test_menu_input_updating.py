from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[1]
SOURCE = (ROOT / "native/runner/test_menu.cpp").read_text(encoding="utf-8")


def function_body(name):
    start = SOURCE.index(name)
    opening = SOURCE.index("{", start)
    depth = 1
    for index in range(opening + 1, len(SOURCE)):
        if SOURCE[index] == "{":
            depth += 1
        elif SOURCE[index] == "}":
            depth -= 1
            if depth == 0:
                return SOURCE[opening + 1:index]
    raise AssertionError(f"unclosed function {name}")


def source(path):
    return (ROOT / path).read_text(encoding="utf-8")


class TestMenuInputUpdatingTests(unittest.TestCase):
    def test_native_input_builds_snapshot_without_io_or_drawing(self):
        body = function_body("void testMenuApplyNativeInput(")
        self.assertIn("testMenuLayout()", body)
        self.assertIn("publishedDrawList =", body)
        for forbidden in (
            "configManager->", "safeExistingFile(", "readFileBytes(",
            ".saveFile(", ".loadFile(", "restoreBindingsFile(",
            "applyBindings(", "DrawText(", "DrawRectangle",
            "sleep_for(",
        ):
            self.assertNotIn(forbidden, body)

    def test_draw_replays_snapshot_and_executor_owns_delayed_work(self):
        draw = function_body("void testMenuDrawOverlay(")
        self.assertIn("publishedDrawList", draw)
        self.assertIn("DrawText(", draw)
        self.assertIn("DrawRectangleRec(", draw)
        self.assertLess(draw.index("lock(drawMutex)"), draw.index("sleep_for("))
        self.assertNotIn("testMenuLayout(", draw)
        self.assertNotIn("configManager", draw)

        executor = function_body("void startPersistenceLocked(")
        self.assertIn("persistenceQueue.front()", executor)
        self.assertIn("persistenceQueue.pop_front()", executor)
        self.assertIn("DRAKENGARD_MENU_SAVE_DELAY_MS", executor)

    def test_persistence_is_lazy_drained_and_revision_ordered(self):
        executor = function_body("void startPersistenceLocked(")
        controls = function_body("void configureTestMenuControls(")
        self.assertNotIn("std::thread", controls)
        enqueue = function_body("bool queuePersistence(")
        self.assertIn("startPersistenceLocked()", enqueue)
        shutdown = function_body("void testMenuShutdown(")
        self.assertIn("persistenceAccepting = false", shutdown)
        self.assertNotIn("persistenceQueue.clear()", shutdown)
        self.assertIn("persistenceThread.join()", shutdown)
        self.assertIn("persistenceQueue.empty() && persistenceStopping", executor)
        self.assertIn("~TestMenuShutdownGuard()", source("native/runner/main.cpp"))

        for revision in ("controlsRevision", "mouseRevision", "bindingsRevision", "loadToken"):
            self.assertIn(revision, SOURCE)
        self.assertIn("const auto revision = ++controlsRevision", SOURCE)
        self.assertIn("const auto revision = ++mouseRevision", SOURCE)
        self.assertIn("const auto revision = ++bindingsRevision", SOURCE)
        self.assertIn("const auto token = ++loadToken", SOURCE)
        self.assertIn("if (revision == controlsRevision)", SOURCE)
        self.assertIn("if (revision == mouseRevision)", SOURCE)
        self.assertIn("if (revision == bindingsRevision)", SOURCE)
        commit = SOURCE.split("auto commit =", 1)[1].split("const auto captureAt", 1)[0]
        self.assertIn("bindings = candidate", commit)
        self.assertIn("candidate = std::move(candidate)", commit)
        self.assertIn("readFileBytes(path, previous, &why)", commit)
        self.assertIn("restoreBindingsFile(path, existed, previous, &rollbackError)", commit)
        self.assertNotIn("configManager->", function_body("void testMenuLayout("))
        self.assertEqual(SOURCE.count("configManager->snapshot()"), 1)
        self.assertIn("cachedConfig.controls = persistedConfig.controls", SOURCE)
        self.assertIn("cachedConfig.mouse = persistedConfig.mouse", SOURCE)
        self.assertNotIn("persistedConfig = desiredConfig", SOURCE)
        device = function_body("void queueDeviceChange(")
        self.assertIn("const auto controlsRev = ++controlsRevision", device)
        self.assertIn("const auto bindingRev = ++bindingsRevision", device)
        self.assertIn("if (controlsRev == controlsRevision)", device)
        self.assertIn("if (bindingRev == bindingsRevision)", device)
        self.assertIn("deviceChangePending = true", device)
        self.assertIn("deviceChangePending = false", device)
        self.assertIn("if (deviceChangePending) return", device)
        layout = SOURCE.split("void testMenuLayout() {", 1)[1]
        self.assertIn("editableButton({32, 110, 42, 28}", layout)
        self.assertIn("editableButton({88, float(y), 30, 28}", layout)
        self.assertIn("editableButton({32, 112, 34, 28}", layout)
        reset = SOURCE.split('editableButton({32, 456, 120, 24}, "Reset layout")', 1)[1].split("if (!error.empty())", 1)[0]
        self.assertIn('if (!bindingsReady) { error = "Bindings are still loading"; }', reset)
        self.assertLess(reset.index("if (!bindingsReady)"), reset.index("const auto previousBindings = bindings"))
        self.assertIn("++loadToken", reset)
        self.assertIn("bindingsReady = true", reset)
        self.assertIn("persistedBindings = defaultsBindings", reset)
        self.assertIn("bindingsReady = true", reset.split("if (!queuePersistence", 1)[1])
        self.assertIn("const auto previousBindings = bindings", reset)
        self.assertIn("const bool previousBindingsReady = bindingsReady", reset)
        self.assertIn("bindings = previousBindings", reset)
        self.assertIn("if (revision == bindingsRevision)", reset)
        self.assertIn("deviceChangePending", SOURCE)

    def test_generation_changes_cancel_pending_input_and_gate_repeat_edges(self):
        worker = source("native/runner/host_pad_input.cpp")
        self.assertIn("lastPublishedGeneration", worker)
        self.assertIn("currentSettingsGeneration!=settingsGeneration", worker)
        self.assertIn("if (virtualPadEnabled && settingsChanged)", worker)
        self.assertIn("publishCaptureNeutral()", worker)
        self.assertIn("ui.keyTapped[i]=physical.keyPressedEdges[i]||(physical.keyDown[i]&&!previousKeys[i])", worker)
        self.assertIn("std::unique_lock settingsPublishLock(controlSettingsMutex)", worker)
        capture = worker.index("const bool captureNow=drakengard::testMenuBindingCaptureActive()")
        f11 = worker.index("HostUiAction::ToggleBorderless", capture)
        self.assertLess(capture, f11)
        self.assertIn("!consumedByCapture && physical.focused && ui.keyTapped", worker[f11 - 250:f11])

        arrows = source("native/runner/host_arrow_input.cpp")
        self.assertIn("if(down&&!rawKeyDown[index])rawKeyEdges[index]=true", arrows)
        self.assertIn("vk==VK_SHIFT", arrows)
        self.assertIn("vk==VK_CONTROL", arrows)
        self.assertIn("vk==VK_MENU", arrows)
        self.assertIn("padEdges[4+i]|=!old[i]&&padButtons[4+i]", arrows)
        self.assertIn("rawKeyDown[i]=(keys[code>>3]", arrows)
        self.assertIn("if(down&&!rawKeyDown[i])out.keyPressedEdges[i]=true", arrows)
        self.assertIn("rawKeyDown[i]=down", arrows)
        self.assertIn("out.keyDown=rawKeyDown", arrows)
        self.assertIn("XI_RawKeyRelease", arrows)
        self.assertIn("rawKeyDown[i]=key&&(GetAsyncKeyState(key)&0x8000)!=0", arrows)
        self.assertIn("RAWINPUTDEVICE devices[]{{0x01,0x02,RIDEV_REMOVE,nullptr},", arrows)
        self.assertIn("{0x01,0x06,RIDEV_REMOVE,nullptr}", arrows)

        main = source("native/runner/main.cpp")
        self.assertIn("~TestMenuShutdownGuard()", main)
        self.assertLess(main.index("configureTestMenuControls("), main.index("TestMenuShutdownGuard"))


if __name__ == "__main__":
    unittest.main()
