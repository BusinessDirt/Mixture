# Rendering expansion implementation plan

> For agentic workers, use superpowers:executing-plans one PR at a time. All boxes describe future work.

**Goal** — Compare the playable scene across native raster backends and one optional shadow effect.

**Architecture** — Extend the [RHI design](../specs/2026-12-29-rhi-design.md). Match the same camera, material, resolution and color space before comparing performance. Keep unsupported features opt-in and independently testable.

**Tech stack** — Premake, C++23, Google Test, Python and the platform tools in each task.

**Spec** — [Roadmap](../../../ROADMAP.md) and [execution order and common gates](2026-12-31-execution-index.md).

## Global constraints

Apply the index gates to every task. Names below are proposed additions unless identified as existing. Paths use the index roots. Each PR owns its tests and evidence.

## Review focus

- An unsupported feature never selects an invalid pipeline.
- Failed startup releases partial objects.
- Resize waits for every backbuffer user.
- Reload cannot recycle in-flight descriptors.
- A missing ray tracing feature preserves raster shadows.

## R1 · capabilities and reference after playable

**Files** — H/Render/RHI/IGraphicsDevice.hpp, new H/Render/RHI/DeviceCapabilities.hpp, Mixture/src/Platform/{Vulkan,Metal}/Device.cpp, T/{RecordingList.hpp,GraphicsTests.cpp,VulkanGraphicsTests.cpp,RenderGraphTests.cpp}, Scripts/python/BenchmarkEditor.py, Tests/GRAPHICS.md.

**Interfaces** — Propose `virtual auto GetCapabilities() const -> DeviceCapabilities` with a conservative default. Report supported sample counts, texture and binding limits, timestamp support, memory reporting, queue families and optional ray features. Distinguish unavailable measurements from zero.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// LegacyDeviceFallback
EXPECT_FALSE(legacy.GetCapabilities().RayShadows);
// UnsupportedSamples
EXPECT_EQ(selectedSamples, 1u);
```

- [ ] Inventory current device queries and keep existing overrides authoritative. Add default-device tests before native probes. Split Vulkan and Metal probe changes into separate PRs. Enable only features both supported and activated on the created device.
- [ ] Capture the shared GLB at fixed 1280×720, one sample and a fixed camera, recording background, interior, UV orientation and depth samples. Add a receiver plane for shadow comparisons using the same fixture in both modes. Record baseline raster shadow method and image before R4.
- [ ] Save reference images and a machine-readable manifest with GPU, OS, driver, SDK, build SHA, color space and timing setup. Compare three warm trials of 600 frames after 120 warmup frames. Report p50/p95/p99 and peak GPU memory or explicit unavailability. No cross-device speedup claims.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.

## R2 · Windows D3D12 bootstrap after R1

**Files** — Mixture/premake5.lua, vendor/premake/customizations/common_config.lua, M/Render/RHI/IGraphicsContext.cpp, M/Render/ImGui/Context.cpp, new Mixture/include/Platform/D3D12/{Context,Device,Swapchain}.hpp and Mixture/src/Platform/D3D12/{Context,Device,Swapchain}.cpp, new T/D3D12GraphicsTests.cpp, Tests/premake5.lua.

**Interfaces** — Implement existing IGraphicsContext and required device methods on Windows. Internal `auto PresentClear(std::array<float, 4> rgba) -> bool` belongs to the bootstrap test harness. Unsupported operations return actionable failure. Keep ImGui unavailable until R3.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// BootstrapResize
ASSERT_TRUE(PresentClear({0.f, 1.f, 0.f, 1.f}));
EXPECT_GT(completedFence, previousFence);
EXPECT_EQ(debugErrors, 0u);
```

- [ ] Filter new files and link d3d12, dxgi and dxguid only on Windows. Test unsupported requests elsewhere. Enable the debug layer before creation, select a capable adapter and record hardware versus WARP. Wrap COM, event and fence ownership with RAII.
- [ ] Create direct queue, flip swapchain, RTVs and per-slot allocators. Transition present to render target and back. Signal on submission and reset only after completion. Handle zero extent, resize, failed initialization and device removal without indefinite waits.
- [ ] On Windows run a visible clear, resize, minimize, restore and shutdown with debug messages captured. Verify green readback, monotonic fences and zero live application objects. WARP evidence is separate from native presentation.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.

## R3 · Windows fixture parity after R2

**Files** — New Mixture/src/Platform/D3D12/{Resources,Descriptors,Pipeline,CommandList,ImGui/Context}.cpp and matching Mixture/include/Platform/D3D12 headers. Edit M/Assets/Shaders/{ShaderCompiler,SlangShaderReflector}.cpp, M/Render/ImGui/Context.cpp, M/Render/Graph/SubmissionPlan.cpp, T/D3D12GraphicsTests.cpp, Editor/premake5.lua.

**Interfaces** — Use existing Slang DXIL target. Add internal `auto BuildRootLayout(const MaterialSchema& schema) -> std::expected<RootLayout, std::string>` with A3 bindings plus reflected stage, space, register and resource class. Reuse completion tokens for descriptor and upload retirement.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// DescriptorFence
EXPECT_NE(liveSlot, nextSlot);
// FixtureReload
EXPECT_EQ(brokenEditPixels, referencePixels);
EXPECT_EQ(debugErrors, 0u);
```

- [ ] Implement checked upload footprints, aligned constants, resource views and per-frame descriptor ranges. Map graph state and ownership to D3D12 transitions, UAV and aliasing barriers. Keep placement disabled until proven.
- [ ] Validate reflected register collisions, missing bindings and stage visibility before caching root signatures and PSOs. Record indexed draws. Enable ImGui factory, font upload and resize with the same fence discipline.
- [ ] Compare R1 readback, hot reload, resize and delayed retirement on named Windows hardware. Reject a malformed binding and verify recovery with debug layer and GPU validation. Rebuild Vulkan and Metal to detect interface regressions.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.

## R4 · one ray shadow prototype

**Files** — New H/Render/RayShadows.hpp, M/Render/RayShadows.cpp, Assets/Shader/RayShadows.slang, Mixture/src/Platform/Vulkan/RayShadows.cpp, M/Render/SceneRenderer.cpp, T/{RenderGraphTests,VulkanGraphicsTests}.cpp, Tests/GRAPHICS.md.

**Interfaces** — Propose Vulkan ray queries for the first supported physical device after R3. Add `bool CanUseRayShadows(const DeviceCapabilities& caps)` and `void AddRayShadowPass(RenderGraph& graph, const SceneView& view)`. If only DXR hardware is available select D3D12 after R3 and record the substitution.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// RayFeatureDisabled
EXPECT_EQ(rayBuildCount, 0u);
EXPECT_EQ(output, rasterReference);
// MovingInstance
EXPECT_NE(initialMask, movedMask);
```

- [ ] Require acceleration structures, supported shader path and enabled buffer addressing. Key bottom-level structures by mesh revision. Build or update top-level instances from frozen transforms. Declare scratch, geometry, acceleration and mask dependencies. Pin until every queue completes.
- [ ] Use the same light and receiver in raster and ray modes. Keep raster active when disabled, unsupported or allocation fails. Rebuild after mesh replacement and update after motion. Reject stale completions.
- [ ] Capture matching images, GPU timestamps for build and trace, frame distribution and peak memory on the same device. Verify moving occlusion, fallback and clean validation. Mark blocked if no supported hardware.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.

## R5 · portability per device family

**Files** — Mixture/src/Platform/{Metal,Vulkan,D3D12}/RayShadows.cpp as applicable, matching platform headers, H/Render/RHI/DeviceCapabilities.hpp, T/{GraphicsTests,VulkanGraphicsTests,D3D12GraphicsTests}.cpp, Tests/GRAPHICS.md.

**Interfaces** — Preserve the R4 pass interface. One PR per additional backend and independently validated hardware family. Do not enable a backend merely because shader compilation succeeded.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// ForcedFallback
EXPECT_FALSE(rayCommandsRecorded);
EXPECT_EQ(output, rasterReference);
```

- [ ] Port only after R4 output is reproducible. Map native acceleration lifetime, feature negotiation and shader bindings. Exercise unsupported devices and forced feature-off mode even on capable hardware.
- [ ] Publish the R4 comparison per device including unsupported features, validation messages and numerical tolerances. Keep unsupported adapters on the R1 raster path.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.
