# First playable milestone implementation plan

> For agentic workers, use superpowers:executing-plans one PR at a time. All boxes describe future work.

**Goal** — Move the reopened entity and trigger one sound with a gamepad, then restart twice.

**Architecture** — Feed actions into existing fixed ticks. Keep a disposable scene, device lifetime and decoded clip lifetime separate. Install controls only for the active play session.

**Tech stack** — Premake, C++23, Google Test, Python and the platform tools in each task.

**Spec** — [Roadmap](../../../ROADMAP.md) and [execution order and common gates](2026-12-31-execution-index.md).

## Global constraints

Apply the index gates to every task. Names below are proposed additions unless identified as existing. Paths use the index roots. Each PR owns its tests and evidence.

## Review focus

- Unplug while moving produces neutral input.
- Text focus consumes edges.
- Malformed WAV never reaches playback.
- Unloading an active clip cannot invalidate samples.
- Stop clears all voices and subscriptions.

## Controllers · after A4 in the main queue

**Files** — New H/Input/Actions.hpp, M/Input/Actions.cpp, H/Events/GamepadEvent.hpp. Edit M/Core/{Window,Application,FrameClock}.cpp, H/Core/FrameClock.hpp, E/UILayer.cpp, T/{EventTests,CoreTests}.cpp.

**Interfaces** — Add `void Actions::Sample(const PadSample& pad, bool captured)` and `auto Actions::ConsumeTick() -> ActionState`. PadSample owns device ID, connection, axes and buttons. ActionState contains MoveX, MoveY and TriggerPressed. Preserve existing keyboard TickInput methods.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// UnplugMoving
EXPECT_FLOAT_EQ(disconnected.MoveX, 0.f);
// EdgeAcrossTicks
EXPECT_TRUE(first.TriggerPressed);
EXPECT_FALSE(second.TriggerPressed);
EXPECT_FALSE(whileTyping.TriggerPressed);
```

- [ ] Enumerate mapped GLFW pads at startup, reconcile connect/disconnect on owner thread and restore any previous callback on teardown. Inject samples for tests. Clamp axes, invert Y consistently and rescale radial magnitude above a proposed 0.15 dead zone to [0,1].
- [ ] Bind left stick and WASD to movement and gamepad south button or Space to trigger. Suppress captured devices and clear held actions on focus loss or disconnect. Require release before retrigger. Preserve an edge through zero ticks and consume it once over four catch-up ticks.
- [ ] Test axis boundaries, NaN, hot plug and capture. Record a physical controller model, disconnect and text-edit smoke. Synthetic cases alone do not prove device behavior.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.

## Sound · short clips after A1

**Files** — New H/Audio/{AudioClip,Mixer}.hpp, M/Audio/{AudioClip,Mixer,AudioDevice}.cpp. Edit H/Assets/IAsset.hpp, M/Assets/{AssetManager,AssetFileResolver}.cpp, M/Core/Application.cpp, Mixture/premake5.lua, T/{AssetTests,CoreTests}.cpp, Scripts/python/PlayableFixture.py.

**Interfaces** — Reserve AudioClip = 6 only if still free immediately before Count. Add `auto DecodeWav(std::span<const std::byte> data) -> std::expected<Ref<AudioClip>, std::string>` and `auto Mixer::Play(Ref<const AudioClip> clip, float gain, bool loop) -> VoiceHandle`. Use a generation per voice slot.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// TruncatedChunk
EXPECT_FALSE(DecodeWav(truncated));
// ReleasedClipStillPinned
EXPECT_GT(nonzeroFrames, 0u);
// StaleVoiceCannotStopReplacement
EXPECT_FALSE(mixer.Stop(oldHandle));
```

- [ ] Generate a short nonmusical click WAV with UUID 103. Validate RIFF/WAVE, odd padding, chunk bounds, PCM16 mono/stereo, sample rate, frame alignment and a short-clip byte cap before allocation. Reject unsupported encodings explicitly.
- [ ] Use an offline mixer first. Bound voices and command queue. Clamp volume, loop at frame boundaries and invalidate stale handles. Hold immutable samples through playback. Retire references outside the callback. Test volume, stop, end, loop, unload and queue pressure.
- [ ] Propose a pinned miniaudio device adapter after dependency and license review. Keep callback free of logging, locks, allocation and registry access. Allow silent startup, stop device callbacks before draining voices and destroying assets.
- [ ] Compare exact offline sample frames, exercise no-device startup and shutdown during playback. Record separate audible device smoke. Defer spatial emitters and long-clip streaming.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.

## Play mode · after A4, Controllers and Sound

**Files** — New EI/PlaySession.hpp, edit EI/{MainLayer,EditorContext}.hpp, E/{MainLayer,UILayer}.cpp, H/Scene/SceneDocument.hpp, M/Scene/SceneDocument.cpp, T/EditorContextTests.cpp, Scripts/python/SmokePlayable.py.

**Interfaces** — Add `bool PlaySession::Start(EditorContext& context)`, `void PlaySession::Tick(float dt, const ActionState& actions)` and `void PlaySession::Stop()`. Own a scene clone and session-scoped subscriptions. Borrow the context until detach.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// TwoRestarts
EXPECT_EQ(starts, 3u);
EXPECT_EQ(triggeredVoices, 3u);
EXPECT_EQ(activeVoicesAfterStop, 0u);
EXPECT_EQ(savedBytesBefore, savedBytesAfter);
```

- [ ] Use A4 capture and instantiate. Preserve authoring scene and selection. Bind the fixture entity and click UUID by persisted data. Switch rendering, demand and inspector together. Disable authoring saves during play and recover cleanly from clone failure.
- [ ] OnFixedUpdate moves by axis × speed × dt and triggers one voice per press. Stop removes subscriptions, cancels demand, stops owned voices, drains deferred play edits and restores authoring references. Make repeated stop safe during detach.
- [ ] Run `python3 Scripts/python/SmokePlayable.py --editor "$EDITOR" --scenario play` with injected actions through three sessions. Require equal displacement at equal tick counts, one trigger per session and unchanged disk bytes. Repeat with a real pad and audio device before milestone acceptance.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.
