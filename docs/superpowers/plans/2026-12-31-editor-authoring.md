# Editor authoring implementation plan

> For agentic workers, use superpowers:executing-plans one PR at a time. All boxes describe future work.

**Goal** — Browse and assign the playable assets without eager loading.

**Architecture** — Adapt ContentBrowserPanel in place. Use EditorContext::Defer for owner-thread edits. Keep reusable file and registry operations in the engine.

**Tech stack** — Premake, C++23, Google Test, Python and the platform tools in each task.

**Spec** — [Roadmap](../../../ROADMAP.md) and [execution order and common gates](2026-12-31-execution-index.md).

## Global constraints

Apply the index gates to every task. Names below are proposed additions unless identified as existing. Paths use the index roots. Each PR owns its tests and evidence.

## Review focus

- Watcher floods coalesce.
- Stale drags fail after deletion.
- Thumbnail eviction respects GPU pins.
- A failed second rename rolls back.
- Scene replacement invalidates history.

## B1 · incremental catalog alongside A2

**Files** — EI/Panels/ContentBrowserPanel.hpp, E/Panels/ContentBrowserPanel.cpp, E/UILayer.cpp, new EI/AssetBrowserModel.hpp, M/Assets/{AssetRegistry,AssetManager}.cpp, M/Util/FileSystemWatcher.cpp, T/{EditorContextTests,AssetTests}.cpp.

**Interfaces** — Add `void AssetBrowserModel::Apply(std::span<const CatalogChange> changes)` and `auto Filter(std::string_view name, AssetType type) const -> std::vector<UUID>`. CatalogChange owns relative path, type, UUID, revision, operation and error text. Use None as the all-types filter.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// BrowserFiltersWithoutLoading
EXPECT_EQ(model.Filter("TRI", AssetType::Mesh), std::vector<UUID>{UUID(71)});
EXPECT_EQ(payloadReads, 0u);
// BrowserDetached
EXPECT_EQ(callbacksAfterDetach, 0u);
```

- [ ] Seed once from GetAssets plus folder and failed-import rows keyed by normalized relative path. Keep back navigation, empty folders and unindexed files. Replace per-draw directory enumeration and extension guessing. Hide sidecars, reject paths outside root and display error details.
- [ ] Queue owned watcher deltas, merge by path and revision, reconcile overflow with a background snapshot. Drop stale results after root changes. Drain on the application thread outside registry locks. Unsubscribe before panel destruction.
- [ ] Inject create, duplicate, rename and delete bursts while a name/type filter is active. Verify unaffected rows keep selection and malformed files remain visible.
- [ ] Open the shared root in Editor, filter to triangle, repair a malformed sibling externally and verify only changed rows refresh. No GetAsset calls during browsing.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.

## B2 · typed edits after A3

**Files** — New EI/AssetEdits.hpp, EI/ThumbnailCache.hpp, H/Assets/AssetFileOperations.hpp, M/Assets/AssetFileOperations.cpp. Edit EI/EditorContext.hpp, E/Panels/{ContentBrowserPanel,InspectorPanel}.cpp, M/Assets/{AssetRegistry,AssetSerializer}.cpp, T/{EditorContextTests,AssetTests}.cpp.

**Interfaces** — Use `struct AssetDrag { UUID ID; AssetType Type; };` serialized as validated value bytes. Add `bool Assign(EditorContext& context, UUID entity, AssetDrag value)` and `auto MoveAsset(UUID id, const std::filesystem::path& relative) -> std::expected<void, std::string>`. Resolve the current target again when applying.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// AssignmentUndo
EXPECT_FALSE(Assign(context, entity, {71, AssetType::Material}));
EXPECT_TRUE(Assign(context, entity, {72, AssetType::Material}));
// PairMoveSecondRenameFails
EXPECT_TRUE(exists(oldSidecar));
EXPECT_TRUE(exists(oldPayload));
```

- [ ] Use a byte-limited LRU keyed by UUID, generation and preview size. Request visible thumbnails only. Test with a two-entry budget and three images. Remove entries logically before releasing GPU pins at slot completion.
- [ ] Validate payload length, registry type and entity lifetime. Queue assignment with old and new UUIDs. Undo and redo through the same path. Clear history in SetScene. Test deleted source, scene switch, wrong type and repeated undo.
- [ ] Under the sidecar synchronization boundary preflight destination, type root, collisions and symlinks. Move payload and metadata together, roll back partial failure, report rollback failures with both paths. Publish catalog changes after unlock. Warn before deleting referenced assets and report unknown references if the index is incomplete.
- [ ] Verify material assignment changes the preview, undo restores it and a move preserves identity. Repeat A4 reopen after redo. Test warning cancellation leaves both files untouched.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.
