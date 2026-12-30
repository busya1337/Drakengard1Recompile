# Drakengard PAL RU: thread ownership and execution order

Proposal for SLES-52322 1.01. The rendering baseline is `ea62d8a`; the input review covers `0c9a863` and `4700728`. The [goal is a fully native PC port](native-port-goal.md). Hardware latency measurements are pending.

## 1. Who owns game state?

The game thread owns changes to the world. It determines when the game observes input, hits, and completed loads. Workers receive data with a defined lifetime and return results. Their completion order must never determine the order of game events.

References to EE, HLE, VIF/VU, GIF/GS, and SPU below describe the transitional runner. As functions move over, the game thread takes ownership of their state and events. In the native build it calls game systems directly, sends scenes to the renderer, and sends sound events to the mixer. It runs without a guest scheduler, PS2 cycle counter, RPC, emulated interrupts, or a VBlank dependency.

```text
OS main thread ── window size, cursor mode, window actions ────────────┐
Input ─────────── device state, button presses, mouse movement ───────┤
Storage ←──────── requests ───────→ buffers and status ───────────────┤
CPU jobs ←─────── snapshots ──────→ local results ────────────────────┤
                                                                     ▼
                                                               Game thread
                                                               │    │    │
                                           Sound events ───────┘    │    └─ Save writes
                                                 ↓                  ↓
                                            Mixer → PCM        Native scene
                                                 ↓                  ↓
                                            Audio output       Renderer → GPU
                                                                           ↓
                                                            Completed frame → Present
```

Arrows show dependencies. Several roles can share a thread. Each operation has one producer: once a native pass replaces a GS pass, stop issuing the corresponding GS work.

| Executor | Owns | What can delay it |
|---|---|---|
| OS main thread | Window, GLFW/raylib events, cursor, UI commands | Brief event handling. Move loading, GS waits, and swap off this thread. |
| Input | Device handles, focus sampling, physical input history, menu and hotkey events | Next poll or device event |
| Game thread | World state, physics, AI, scripts, timers, applying task results | Required gameplay dependencies and simulation pacing |
| Asset reader | File handles, staging buffers, cache | Storage latency. Start with one sequential reader. |
| Shared CPU pool | Isolated jobs with no writes to the live world | Input readiness. Introduce the pool only for measured workloads. |
| Graphics thread | Graphics resources, GPU submission, image publication | Buffer availability and dependencies between passes |
| Presentation | Acquired texture, presentation context, swap | Texture readiness, driver, VSync |
| Audio callback | Consuming prepared PCM | No waits, allocations, or file operations inside the callback |

Keep the existing executors and add only the reader initially. Avoid reserving a core per subsystem. On slower CPUs, independent CPU jobs can run sequentially on the game thread. Choose the pool size from step times, queue depths, and core utilization. Graphics calculations always run on the GPU.

## 2. Timing and simulation boundaries

- Track EE cycles, VBlank counts, world updates, input latches, source frames, and actual presentations separately. PAL 50 Hz describes the field rate in the relevant video mode. Derive physics timing from original update traces before selecting a timestep.
- `native/runner/cmake/scheduler.cmake` can advance directly to events during catch-up. Preserve timer, interrupt, DMA, and audio sample ordering. Advancing cycles must never create an extra gameplay step. Record `DRAKENGARD_EE_CATCHUP`, held VBlanks, and skipped cycles during comparisons.
- At existing execution boundaries the EE latches input, applies due device completions, executes the original gameplay phases, and publishes visual data. Follow the order observed in the game. Operations may occur several times per field. Deliver required RPC responses at their original boundaries, even within a frame.
- Treat pausing, minimizing, losing focus, and disabling presentation as separate states. A minimized window can skip presentation. A paused game may still need menus, input, and device services. Resuming must not trigger a burst of artificial steps for the time spent paused.

## 3. Input and window management

### Implemented at `4700728`

- `native/runner/main.cpp` starts the input worker before `runtime->run()`. `host_pad_input.cpp` targets a 4 ms period and skips overdue polls. `host_arrow_input.cpp` samples Windows or Linux devices and focus. The worker handles F10 menu input and detects F8/F9/F11. Gameplay publication requires `DRAKENGARD_VIRTUAL_PAD`; `DRAKENGARD_PAD_CONTROL` selects a diagnostic file source.
- The window thread pumps OS events, manages cursor capture, draws the menu, and drains queued UI actions. If the worker fails to start or exits, `pollVirtualPadInput()` resumes window-thread sampling. Preserve a single publisher across this handoff and join the worker before destroying the window.
- `game_input.cpp` keeps the latest held state and axes, accumulates press edges, and latches them at `gameInputAdvance`. The game controls repeat. `direct_input.cpp` consumes accumulated relative mouse movement at the game tick. Repeated reads within one interval must agree.

### Remaining work and regression tests

1. **Give the game thread sole ownership of camera state.** Window capture changes and device changes currently call `directInputResetMouseLook()` on the window thread while game hooks update the same camera offsets, counters, and tick state. Publish a reset request and clear the shared mouse accumulator under its lock. Consume the request on the game thread before either the next mouse tick or camera application, whichever comes first. Test focus loss, F10, and device changes between those hooks under ThreadSanitizer. No old delta may reach the next camera.
2. **Cancel stale input at source transitions.** A disconnected physical pad currently produces neutral buttons with the virtual port still connected. With focus retained, this preserves pending presses. Set `cancelPending` when the selected physical pad disconnects. Keep keyboard and file-driven input independent of pad presence. Test the actual sample-to-publication path: press `0x4000`, disconnect before `gameInputAdvance`, then assert zero raw and canonical presses. Repeat for focus loss, rebinding, profile changes, and worker failure. Apply profile changes at a sample boundary so a menu edit cannot publish another sample using the previous mapping.
3. **Keep the poll loop independent of menu drawing and disk access.** `testMenuApplyNativeInput()` and `testMenuDrawOverlay()` currently share `uiMutex` across the full layout pass, including binding file I/O on the input side. Transfer compact menu events and a consistent capture state. Draw from a snapshot and perform settings persistence outside the polling loop and shared lock. Preserve save errors and rollback. Delay drawing and saving separately by 100 ms while sampling; record the worker’s maximum gap and verify the input stream continues.
4. **Reserve global shortcuts.** Keep F8 (diagnostics), F9 (performance overlay), F10 (menu), and F11 (window mode) unavailable for gameplay actions and directions in the launcher and both in-game input paths. Ignore only the reserved assignments in older profiles. During rebinding, pressing F8, F9, or F11 must preserve the previous binding without triggering the shortcut. F10 remains the menu toggle. Verify that other function keys can still be assigned.
5. **Test edges before publication.** Keyboard state snapshots miss a press released entirely between polls. Linux `readPadEvents()` also reduces a batch to its final state. Preserve press edges supplied by event sources through mapping and latching. Test down and up in one batch, a delayed poll, held input across focus changes, and reconnect. Document limits of state-only APIs. The latch mask also merges repeated presses of one button within a game interval; check the original behavior before introducing a queue.

### Measurements

Enable `DRAKENGARD_INPUT_PUMP_LOG=1`. Read `[host-input-worker]` for sampling rate and maximum gap and `[input-pump]` for window-loop timing. Record sample time, consuming game step, and first presented frame carrying that step to separate device polling, game latency, and display latency. Compare ordinary play, capture, a stalled swap, and slow settings writes. Hardware tests should cover Windows and Linux, relative mouse motion, D-pad and analog triggers, disconnect/reconnect, and fallback after a worker error.

## 4. Assets, video, and saves

See the [unpacked filesystem plan](unpacked-filesystem-plan.md). Background reading applies to both an ISO and extracted files. The native loader needs a resource ID, offset, and size. Keep logical sector numbers only at compatibility boundaries where the game still requests them.

**Current risks:** `native/runner/sif_transport.cpp:841–862` calls `channel.receive` while holding `nativeSifBridgeMutex()`. A file read at line 542 can write directly into guest RAM. `native/runner/iso_media.cpp:92–98` changes the stream position with `seekg/read`. Moving the whole operation to a worker could race on guest memory or the shared file position.

1. Start with prefetching based on a recorded trace. A reader with its own handle publishes immutable blocks. On a miss, use the existing synchronous path with an independent handle. Verify the bytes and measure the cache benefit before changing RPC behavior.
2. Under a short lock, copy the request parameters, channel ID, sequence number, and medium and descriptor generations. The EE retains the destination address and write authority. The reader returns an owned buffer, actual byte count, and status. Never retain pointers into an RPC stack frame, live RAM, or a destroyed runtime.
3. Before moving required reads off-thread, give SIF an explicit pending-reply state. Preserve synchronous semantics where calls cannot be deferred. Implement a way to resume the call before moving its I/O. Never wait on a future while holding the SIF lock. While a reply is pending, run only events the scheduler permits. At a mandatory boundary, suspend dependent execution without advancing guest time to compensate for disk latency.
4. The EE checks generations, destination bounds, and operation order. It copies bytes, updates position and status, publishes the reply, and then raises the required interrupt. Serialize `read/seek/close` on one descriptor, overlapping writes, and dependent channel operations. Complete independent requests out of order only where the protocol permits. A cache hit must not expose an event early.
5. Bound both request count and total bytes. Reserve capacity for required reads and streams with deadlines. Cancel speculative prefetches when necessary. Required requests must return data or the original error. Split long reads into cancellable blocks and choose sizes from traces.

**Video:** Bound read-ahead by bytes and playback duration. Initially preserve the timing of IPU processing, DMA consumption, and interrupts. Before moving decoding to a worker, check bitstream dependencies and frame order. A completed image may be skipped at presentation; preserve dependent decoder data and audio. Run visual conversion and compositing on the GPU.

**Saves:** Keep the existing path until load, save, and reload have been verified. If measurements justify it, add a per-slot serial write queue independent of prefetching. Pass an immutable snapshot, retain the slot lease, verify the write, and atomically replace the file in the same directory. Report success only after the operation’s durability requirements are met. Preserve the last valid copy on error or exit. Never cancel an acknowledged save when discarding stale prefetches.

## 5. Physics, AI, and animation

Current handlers interact through shared EE memory. Use `ee_melee_probe.h`, `ee_hit_probe.h`, and `ee_finisher_probe.h` in `native/runner/` to verify behavior. A free-running physics thread could apply results to a later world state.

1. Trace movement, target selection, hit detection, damage, object destruction, and random number consumption. Identify calculations where one object’s result cannot change the next object’s inputs.
2. Start with broad-phase collision detection over a snapshot of bounding volumes. Workers return local candidate lists. The game thread merges them in original order, checks object generations, runs exact tests, and applies changes before the first dependent read. If an earlier collision moved an object, recompute affected pairs or keep the phase sequential.
3. Consider independent environment queries and pathfinding for AI jobs. Keep action selection, shared random number generation, spawning, and scripts on the game thread. Job completion order must never affect target selection. Preserve original rounding rules and the order of dependent calculations.
4. The CPU computes only gameplay anchors, hitboxes, and timing required by mechanics. The GPU computes visual poses, bone palettes, skinning, trails, particles, and lighting. Interpolate only between compatible snapshots. Reset interpolation on teleports and scene changes. Keep interpolated visuals out of collision detection.

Compare each phase against sequential execution at identical steps. Keep parallel work only when the time saved in heavy combat exceeds snapshot, merge, and wait costs. Keep blocking disk reads out of the pool. Jobs must never block on child jobs queued to the same saturated pool.

## 6. Rendering and presentation

**Baseline:** Under `native/runner/`, `cmake/dispatch.cmake` runs `UploadFrame` and offscreen drawing in the window loop. `WindowPresentation` moves blit and swap to a worker. `frame_handoff.h` provides three slots and allows replacement of a waiting image. `gs_gpu_wgl.h` dispatches work and waits for `job.done`; `gs_gpu_glx.h` runs work on the calling thread under a context lock. Measure how much work actually overlaps.

- Measure waits in `GsGifWorkerSyncScope`, VIF/VU queues, `GpuBridge`, WGL/GLX, VRAM readback, frame acquisition, and swap. Test `DRAKENGARD_VIF1_THREAD` and `DRAKENGARD_MTVU` separately against sequential execution. Preserve GIF Path1/2/3 ordering and data availability.
- Give one executor ownership of the graphics command queue and raster context on both operating systems. Reuse existing workers and reduce synchronous handoffs. Queued packets must own their data. Replace stack references in synchronous `runGpuTask` lambdas before making submission asynchronous.
- Separate raylib/GLFW calls and establish context ownership before moving the graphics portion of `UploadFrame` and compositing out of the window loop. Publish UI state and dimensions with a generation number. Keep the presentation context alive until all its resources are released. Never use a context concurrently from two threads.
- **Required work:** Preserve GS operations, uploads, CLUT changes, clears, copies, framebuffer-to-texture dependencies, `SIGNAL/FINISH/LABEL`, and reads into EE memory in order. When the queue fills, pause the producer at a safe boundary without holding locks needed by the consumer. Synchronize guest reads with the relevant commands independently of swap. Continue required operations with presentation disabled. For fully disabled graphics, separately verify whether the game reads GS results.
- **Presentation:** Keep three slots following `Free → Filling → Ready → Presenting → Free`. Replace only an unclaimed `Ready` image and respect GPU dependencies. Never overwrite a texture another context is reading. Retain the current waits initially. Replace the CPU wait in blit with a GPU release fence only after verifying reuse and deletion during resize. A minimized window or slow monitor must never build up a backlog.
- In the native path, the game thread publishes immutable object parameters, gameplay camera coordinates, and references to versioned assets. The GPU performs visual transforms, culling, geometry preparation, texture processing, transparency, HUD rendering, and compositing. Retain each resource version until its last GPU fence completes. Evaluate a move from OpenGL to Vulkan separately.

## 7. Audio and diagnostics

Keep `native/runner/host_audio_queue.h`: one EE producer and one audio callback, PCM at 48 kHz, and a ring of 16,384 stereo frames. Capacity is about 341 ms; actual latency depends on occupancy. Pad underruns with silence and count output lost to overflow. Preserve guest time and SPU ordering. Measure buffered PCM, underruns, and overflows. Consider a separate mixer thread only after profiling and checking SPU/DMA dependencies.

Collect counters locally and publish them periodically. Bound log and diagnostic dump sizes. Count diagnostic drops under overload and mark incomplete reference traces unusable for comparison. Keep file output out of the audio callback and outside game-state locks.

## 8. Reset, failure, and shutdown

- On a scene change, invalidate only jobs associated with that scene. Keep system resources alive. Check generations after SIF reset, file reopen, and object destruction, even when an address is reused. A stale completion releases its buffer without writing to the new world.
- Report the first worker failure to its owner and wake producers and consumers on affected queues. Every wait must have a shutdown or error path. Release SIF, GS, queue, and window locks before joining threads, performing long I/O, or waiting on the GPU.
- On exit, stop accepting new requests, stop input before destroying the window, cancel prefetches, and complete or abort pending guest operations according to their protocols. Keep consumers needed by the EE alive until it exits. Confirm save writes. Detach the audio callback before freeing the ring. Stop presentation and graphics after their final use of resources. Delete GL resources with a valid context. Release RAM and the window only after all users have stopped.

## 9. Rollout and acceptance

| Stage | Change | Acceptance criterion |
|---|---|---|
| 0 | Shared timeline with step, request, and frame IDs | Traces identify who waits for whom and distinguish execution time from queue time. |
| 1 | Verify the existing input worker against section 3 and `DRAKENGARD_PRESENT_STALL_MS=100` | Camera resets are race-free, disconnect cancels pending presses, rebinding consumes shortcuts, and slow drawing, saves, or swap do not stall polling. |
| 2 | One reader and prefetching, then deferred SIF replies one RPC type at a time | Bytes, positions, statuses, DMA and IRQ ordering match. Reset during a read is safe. |
| 3 | Asynchronous graphics packets and independent compositing | No GS operations are lost. Compare matching source frames and GPU profiles. Queue size stays bounded. |
| 4 | One isolated physics calculation in the pool | Pairs, targets, HP, positions, and RNG state match at each step. The expensive phase takes less time. |
| 5 | Native scenes, additional AI jobs, video, and writes | Each subsystem passes its own comparison and shutdown test. |
| 6 | Exclude the PS2 runner and adapters from the native build | The game loop, handlers, and services run without guest memory, a guest scheduler, or device commands. |

For each stage use the same PAL RU build, initial snapshot, and **input recorded by simulation step**. Use isolated save copies and run hidden with sound disabled by default. Compare presentation at 30, 60, and 144 Hz, presentation disabled, and graphics disabled where available. Test audio separately with a synthetic PCM consumer. Start with the unmodified branch as the baseline. Resolve disputed behavior against the original game of the same revision. Record the first divergence.

Stress cases: slow disk, full queues, reordered completions, closing a file or resetting during a read, focus loss, gamepad disconnect, resize, stalled presentation, write failure, and exit during each phase. Test Windows and Linux. Run isolated queue tests for races and lifetime issues under ThreadSanitizer where supported.

Report p50/p95/p99 step and wait times, input age, reads and cache hits, peak queued bytes, audio latency, GPU time, and VRAM readback volume. Count unique GS frames separately from presentations. Accept performance improvements only when the behavior under test is preserved.
