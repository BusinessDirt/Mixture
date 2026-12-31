# Developer tooling implementation plan

> For agentic workers, use superpowers:executing-plans one PR at a time. All boxes describe future work.

**Goal** — Edit shaders safely and run trusted scripts only during play.

**Architecture** — Reuse the existing console, Slang pipeline and disposable play session. Schedule shader authoring after A3 and console integration. Hold scripting until the playable milestone.

**Tech stack** — Premake, C++23, Google Test, Python and the platform tools in each task.

**Spec** — [Roadmap](../../../ROADMAP.md) and [execution order and common gates](2026-12-31-execution-index.md).

## Global constraints

Apply the index gates to every task. Names below are proposed additions unless identified as existing. Paths use the index roots. Each PR owns its tests and evidence.

## Review focus

- Save storms coalesce.
- A broken shader keeps the previous draw.
- Untrusted projects run no code.
- Destroyed entity handles become invalid.
- Failed reload cannot duplicate callbacks.

## Shader editor · console and A3

**Files** — New EI/Panels/ShaderEditorPanel.hpp, E/Panels/ShaderEditorPanel.cpp. Edit E/UILayer.cpp, EI/Panels/ConsoleLogs.hpp, M/Assets/Shaders/{ShaderCompiler,SlangShaderReflector}.cpp, M/Render/PipelineCache.cpp, T/{AssetTests,EditorContextTests}.cpp, Scripts/python/SmokeEditor.py.

**Interfaces** — Add `void QueuePreview(UUID shader, std::string source, uint64_t revision)` and `void ApplyPreview(uint64_t revision)` on the panel model. Own diagnostics with path, line, column and severity.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// ShaderBurst
EXPECT_EQ(compilesAfterQuietPeriod, 1u);
EXPECT_EQ(activeAfterFailure, previousGeneration);
EXPECT_GT(activeAfterRepair, previousGeneration);
```

- [ ] Open the shared shader by UUID, edit an owned buffer and debounce with an injectable clock. Propose 250 ms of inactivity. Coalesce watcher echoes, discard stale results and unsubscribe on close.
- [ ] Present diagnostics through the console and jump to source. Preview A3 reflected values. Compile off-thread, validate bindings and create pipelines on the device owner. Keep the current preview until the candidate succeeds.
- [ ] Extend recovery smoke to inject a bad line then repair it through the panel model. Check line selection, previous pixels, updated generation and no restart on Metal and Vulkan.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.

## Scripting runtime · after play mode

**Files** — New docs/superpowers/specs/scripting-runtime.md, H/Scripting/ScriptRuntime.hpp, M/Scripting/ScriptRuntime.cpp, T/ScriptTests.cpp. Edit Mixture/premake5.lua and EI/PlaySession.hpp.

**Interfaces** — Propose `auto Start(UUID entity, std::string_view source) -> std::expected<void, std::string>`, `void Update(float dt)` and `void Destroy(UUID entity)` on ScriptRuntime. Expose generation-checked entity IDs, local transforms, actions and sound commands only.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// BrokenInstanceIsolation
EXPECT_EQ(healthyUpdates, ticks);
EXPECT_FALSE(oldEntityValid);
EXPECT_EQ(destroysPerInstance, 1u);
```

- [ ] Compare Lua and Wren with the same fixture on packaging, licensing, debugger support, reload state, error isolation and three-platform builds. Record the selected implementation and pinned version before binding one runtime.
- [ ] Default to denied execution even before the editor UI lands. Grant only for a trusted project session. No raw engine pointers. Route mutations to owner-thread boundaries, protect callback calls, invalidate handles on scene swap and release callbacks before scene teardown.
- [ ] Test denied startup, throwing update, deleted entity, restart and cleanup. Require zero callbacks outside play and one create/destroy pair per successfully started instance.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.

## Script editor · after runtime

**Files** — New EI/Panels/ScriptEditorPanel.hpp, E/Panels/ScriptEditorPanel.cpp, M/Assets/ScriptSerializer.cpp. Edit E/{UILayer,Panels/InspectorPanel}.cpp, H/Assets/IAsset.hpp, M/Assets/AssetManager.cpp, M/Scene/SceneDocument.cpp, T/{ScriptTests,EditorContextTests,AssetTests}.cpp.

**Interfaces** — Append Script before Count without renumbering. Add `auto Reload(UUID script, std::string_view source) -> std::expected<void, std::string>` to the selected runtime. Store UUID and named typed properties in a new readable scene version.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// UntrustedReopen
EXPECT_EQ(executedCallbacks, 0u);
// RepairScript
EXPECT_EQ(activeListeners, 1u);
EXPECT_EQ(reloadedProperty, savedProperty);
```

- [ ] Allow source inspection and diagnostics while untrusted. Require explicit session trust before execution. Never trust a flag supplied by scene data. Revoke on project change. Bind script by UUID, preserve unknown properties and support legacy scenes.
- [ ] Compile a candidate before replacing the running instance. Keep the old instance on error, stage compatible property migration, retire old callbacks exactly once and surface diagnostics in the console.
- [ ] Open an untrusted project, grant trust, enter play, break and repair a script, stop twice and reopen. Verify unchanged authoring state and no duplicate events.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.
