#include "Mixture/Assets/UploadScheduler.hpp"
#include "Mixture/Assets/Textures/TextureSerializer.hpp"
#include "Opal/Log.hpp"
#include <spdlog/sinks/ostream_sink.h>
#include <sstream>
#include "Mixture/Assets/AssetDependencies.hpp"
#include "Mixture/Core/Threading/TaskSystem.hpp"
#include <future>
#include <gtest/gtest.h>
#include "Mixture/Assets/RuntimeAssets.hpp"
#include "RuntimeFixtures.hpp"
#include "Mixture/Assets/AssetRegistry.hpp"
#include "Mixture/Assets/AssetManager.hpp"
#include "Mixture/Assets/AssetSerializer.hpp"
#include "Mixture/Assets/Shaders/ShaderAsset.hpp"
#include "Mixture/Assets/Shaders/ShaderCompiler.hpp"
#include "Mixture/Assets/Shaders/SlangShaderReflector.hpp"
#include "Mixture/Assets/Textures/TextureAsset.hpp"
#include "Mixture/Util/FileStreamReader.hpp"
#include <fstream>
#include <stdexcept>
#include <thread>
#include <chrono>
#include <mutex>
#include <unordered_set>
#include "Mixture/Util/FileSystemWatcher.hpp"

using namespace Mixture;

TEST(UUIDTests, ConcurrentGenerationIsSafeAndProducesValidValues)
{
	constexpr size_t threadCount = 8;
	constexpr size_t idsPerThread = 1000;
	std::unordered_set<uint64_t> values;
	std::mutex valuesMutex;
	std::vector<std::thread> workers;

	for (size_t thread = 0; thread < threadCount; ++thread)
	{
		workers.emplace_back([&]()
							 {
            std::vector<uint64_t> localValues;
            localValues.reserve(idsPerThread);
            for (size_t index = 0; index < idsPerThread; ++index)
            {
                UUID id;
                EXPECT_TRUE(id.IsValid());
                localValues.push_back(static_cast<uint64_t>(id));
            }
            std::lock_guard<std::mutex> lock(valuesMutex);
            values.insert(localValues.begin(), localValues.end()); });
	}
	for (auto& worker : workers)
		worker.join();

	EXPECT_EQ(values.size(), threadCount * idsPerThread);
}

class AssetRegistryTests : public ::testing::Test
{
protected:
	void SetUp() override
	{
		AssetRegistry::Get().Clear();
	}

	void TearDown() override
	{
		AssetRegistry::Get().Clear();
	}
};

TEST_F(AssetRegistryTests, NoRedirect)
{
	std::filesystem::path p("Texture.png");
	EXPECT_EQ(AssetRegistry::Get().ResolvePath(AssetType::Texture, p), p);
}

TEST_F(AssetRegistryTests, SimpleRedirect)
{
	AssetRegistry::Get().AddRedirector(AssetType::Texture, "Old.png", "New.png");

	std::filesystem::path resolved = AssetRegistry::Get().ResolvePath(AssetType::Texture, "Old.png");
	EXPECT_EQ(resolved, std::filesystem::path("New.png"));
}

TEST_F(AssetRegistryTests, ChainedRedirect)
{
	AssetRegistry::Get().AddRedirector(AssetType::Texture, "A.png", "B.png");
	AssetRegistry::Get().AddRedirector(AssetType::Texture, "B.png", "C.png");

	std::filesystem::path resolved = AssetRegistry::Get().ResolvePath(AssetType::Texture, "A.png");
	EXPECT_EQ(resolved, std::filesystem::path("C.png"));
}

TEST_F(AssetRegistryTests, LoopDetection)
{
	// A -> B -> A
	AssetRegistry::Get().AddRedirector(AssetType::Texture, "A.png", "B.png");
	AssetRegistry::Get().AddRedirector(AssetType::Texture, "B.png", "A.png");

	// Should return one of them and not crash, and log an error (which we can't easily verify here without a mock logger)
	// Based on implementation:
	// i=0: A->B
	// i=1: B->A
	// ...
	// i=9: B->A
	// Returns A

	std::filesystem::path resolved = AssetRegistry::Get().ResolvePath(AssetType::Texture, "A.png");
	EXPECT_FALSE(resolved.empty());
}

TEST_F(AssetRegistryTests, TypeSeparation)
{
	AssetRegistry::Get().AddRedirector(AssetType::Texture, "X", "Y");

	// Should not affect Mesh type
	EXPECT_EQ(AssetRegistry::Get().ResolvePath(AssetType::Mesh, "X"), std::filesystem::path("X"));

	// Should affect Texture type
	EXPECT_EQ(AssetRegistry::Get().ResolvePath(AssetType::Texture, "X"), std::filesystem::path("Y"));
}

TEST_F(AssetRegistryTests, ConcurrentRegistrationAndReadsAreSafe)
{
	constexpr int threadCount = 8;
	constexpr int assetsPerThread = 64;
	std::array<std::vector<UUID>, threadCount> ids;
	std::vector<std::thread> workers;

	for (int threadIndex = 0; threadIndex < threadCount; ++threadIndex)
	{
		workers.emplace_back([threadIndex, &ids]()
							 {
            for (int assetIndex = 0; assetIndex < assetsPerThread; ++assetIndex)
            {
                AssetMetadata metadata;
                metadata.ID = UUID(static_cast<uint64_t>(threadIndex * assetsPerThread + assetIndex + 1));
                metadata.Type = AssetType::Texture;
                metadata.FilePath = "Concurrent/" + std::to_string(threadIndex) + "/" + std::to_string(assetIndex);
                ids[threadIndex].push_back(metadata.ID);
                AssetRegistry::Get().RegisterAsset(metadata);
                EXPECT_TRUE(AssetRegistry::Get().Contains(metadata.ID));
                EXPECT_EQ(AssetRegistry::Get().GetPath(metadata.ID), metadata.FilePath);
            } });
	}
	for (auto& worker : workers)
		worker.join();

	EXPECT_EQ(AssetRegistry::Get().GetAssets().size(), threadCount * assetsPerThread);
	for (const auto& threadIDs : ids)
		for (UUID id : threadIDs)
			EXPECT_TRUE(AssetRegistry::Get().Contains(id));
}

TEST_F(AssetRegistryTests, NormalizedPathIndexSupportsLargeRegistries)
{
	constexpr uint64_t assetCount = 10000;
	for (uint64_t index = 1; index <= assetCount; ++index)
	{
		AssetMetadata metadata;
		metadata.ID = UUID(index);
		metadata.Type = AssetType::Shader;
		metadata.FilePath = "Generated/" + std::to_string(index) + ".spv";
		AssetRegistry::Get().RegisterAsset(metadata);
	}

	for (uint64_t index = 1; index <= assetCount; index += 97)
	{
		const auto metadata = AssetRegistry::Get().FindByPath(AssetType::Shader,
															  "Generated/./" + std::to_string(index) + ".spv");
		EXPECT_EQ(metadata.ID, UUID(index));
	}
	EXPECT_FALSE(AssetRegistry::Get().FindByPath(AssetType::Texture, "Generated/1.spv").ID.IsValid());
}

TEST_F(AssetRegistryTests, RejectsConflictingGUIDsAndPaths)
{
	const AssetMetadata original{UUID(101), AssetType::Texture, "Original.png"};
	EXPECT_TRUE(AssetRegistry::Get().RegisterAsset(original));
	EXPECT_TRUE(AssetRegistry::Get().RegisterAsset(original));

	EXPECT_FALSE(AssetRegistry::Get().RegisterAsset({UUID(101), AssetType::Shader, "Other.spv"}));
	EXPECT_FALSE(AssetRegistry::Get().RegisterAsset({UUID(202), AssetType::Texture, "Original.png"}));
	EXPECT_EQ(AssetRegistry::Get().GetMetadata(UUID(101)).FilePath, original.FilePath);
	EXPECT_FALSE(AssetRegistry::Get().Contains(UUID(202)));
}

TEST(FileSystemWatcherTests, LargeTreeScanTracksChangesWithoutSnapshotCopies)
{
	const std::filesystem::path root = std::filesystem::temp_directory_path() / ("MixtureWatcher-" + std::to_string(static_cast<uint64_t>(UUID())));
	std::filesystem::create_directories(root);
	constexpr size_t fileCount = 1500;
	for (size_t index = 0; index < fileCount; ++index)
	{
		std::ofstream stream(root / (std::to_string(index) + ".asset"));
		stream << index;
	}

	std::atomic<size_t> eventCount = 0;
	FileSystemWatcher watcher(root, [&eventCount](const std::filesystem::path&, FileAction)
							  { ++eventCount; });
	ASSERT_EQ(watcher.GetTrackedFileCount(), fileCount);

	const auto start = std::chrono::steady_clock::now();
	watcher.ScanOnce();
	const auto elapsed = std::chrono::steady_clock::now() - start;
	EXPECT_EQ(eventCount, 0u);
	EXPECT_EQ(watcher.GetTrackedFileCount(), fileCount);
	EXPECT_LT(elapsed, std::chrono::seconds(5));

	std::filesystem::remove(root / "0.asset");
	{
		std::ofstream stream(root / "added.asset");
		stream << "added";
	}
	watcher.ScanOnce();
	EXPECT_EQ(eventCount, 2u);
	EXPECT_EQ(watcher.GetTrackedFileCount(), fileCount);
	std::filesystem::remove_all(root);
}

// --- AssetManager Tests ---

TEST(AssetFileResolverTests, DefaultResolverPreservesTypedRootAndRejectsEscapes)
{
	const std::filesystem::path root = std::filesystem::temp_directory_path() / ("MixtureAssetStrategy-" + std::to_string(static_cast<uint64_t>(UUID())));
	std::filesystem::create_directories(root / "Shader");

	const auto resolver = IAssetFileResolver::Create(root);
	const auto resolved = resolver->Resolve(AssetType::Shader, "Nested/Test.spv");
	ASSERT_TRUE(resolved.has_value());
	EXPECT_EQ(*resolved, std::filesystem::weakly_canonical(root / "Shader/Nested/Test.spv"));
	EXPECT_FALSE(resolver->Resolve(AssetType::Shader, "../../Outside.spv").has_value());
	EXPECT_FALSE(resolver->Resolve(AssetType::Shader, root / "Shader/Test.spv").has_value());

	std::filesystem::remove_all(root);
}

class AssetManagerTests : public ::testing::Test
{
protected:
	void SetUp() override
	{
		// Ensure clean state if possible.
		// AssetManager is singleton, so we rely on its internal cleanup or we assume it's fresh enough.
		// We can call Init/Shutdown to be sure.
		AssetManager::Get().Init();
	}

	void TearDown() override
	{
		AssetManager::Get().Shutdown();
	}
};

TEST_F(AssetManagerTests, SingletonAccess)
{
	AssetManager& am = AssetManager::Get();
	EXPECT_EQ(&am, &AssetManager::Get());
}

TEST_F(AssetManagerTests, DelegatesPathResolutionToConfiguredResolver)
{
	class RejectingResolver final : public IAssetFileResolver
	{
	public:
		std::optional<std::filesystem::path> Resolve(
			AssetType, const std::filesystem::path&) const override
		{
			++Calls;
			return std::nullopt;
		}

		mutable size_t Calls = 0;
	};

	auto resolver = CreateRef<RejectingResolver>();
	AssetManager::Get().SetAssetFileResolver(resolver);

	EXPECT_FALSE(AssetManager::Get().GetAsset(AssetType::Shader, "Test.spv"));
	EXPECT_EQ(resolver->Calls, 1u);
}

TEST_F(AssetManagerTests, GraphicsAPI)
{
	AssetManager::Get().SetGraphicsAPI(RHI::GraphicsAPI::Vulkan);
	EXPECT_EQ(AssetManager::Get().GetGraphicsAPI(), RHI::GraphicsAPI::Vulkan);

	AssetManager::Get().SetGraphicsAPI(RHI::GraphicsAPI::Metal);
	EXPECT_EQ(AssetManager::Get().GetGraphicsAPI(), RHI::GraphicsAPI::Metal);
}

TEST_F(AssetManagerTests, LifecycleIsIdempotentAndResetsState)
{
	AssetManager& manager = AssetManager::Get();
	ASSERT_TRUE(manager.IsInitialized());

	manager.Init();
	EXPECT_TRUE(manager.IsInitialized());

	manager.Shutdown();
	EXPECT_FALSE(manager.IsInitialized());
	EXPECT_EQ(manager.GetGraphicsAPI(), RHI::GraphicsAPI::None);

	manager.Shutdown();
	manager.Init();
	EXPECT_TRUE(manager.IsInitialized());
}

TEST_F(AssetManagerTests, ReloadCallbackRegistrationsAreRemovable)
{
	AssetManager& manager = AssetManager::Get();
	const auto callback = manager.AddReloadCallback([](AssetType, UUID) {});

	EXPECT_TRUE(manager.RemoveReloadCallback(callback));
	EXPECT_FALSE(manager.RemoveReloadCallback(callback));
}

TEST_F(AssetManagerTests, LoadsAssetsOnOwnedExecutorAndWaitsForIdle)
{
	AssetManager& manager = AssetManager::Get();
	const std::filesystem::path root = std::filesystem::temp_directory_path() / ("MixtureAssetIO-" + std::to_string(static_cast<uint64_t>(UUID())));
	const std::filesystem::path shaderDirectory = root / "Shader";
	const std::filesystem::path shaderPath = shaderDirectory / "ExecutorTest.spv";

	std::filesystem::create_directories(shaderDirectory);
	{
		const std::array<char, 4> bytecode{0x03, 0x02, 0x23, 0x07};
		std::ofstream stream(shaderPath, std::ios::binary);
		stream.write(bytecode.data(), static_cast<std::streamsize>(bytecode.size()));
	}

	manager.SetAssetRoot(root);
	const AssetHandle pending = manager.GetAsset(AssetType::Shader, shaderPath.filename());
	ASSERT_TRUE(pending.ID.IsValid());
	EXPECT_EQ(pending.Magic, 0u);

	manager.WaitForIdle();

	const AssetHandle loaded = manager.GetAsset(AssetType::Shader, shaderPath.filename());
	ASSERT_TRUE(loaded);
	Ref<ShaderAsset> shader = manager.GetResource<ShaderAsset>(loaded);
	ASSERT_NE(shader, nullptr);
	EXPECT_EQ(shader->GetBufferSize(), 4u);
	EXPECT_EQ(manager.GetResource<TextureAsset>(loaded), nullptr);

	manager.Shutdown();
	std::filesystem::remove_all(root);
}

TEST_F(AssetManagerTests, ShutdownJoinsActiveReadsBeforeReturning)
{
	AssetManager& manager = AssetManager::Get();
	const std::filesystem::path root = std::filesystem::temp_directory_path() / ("MixtureAssetShutdown-" + std::to_string(static_cast<uint64_t>(UUID())));
	const std::filesystem::path shaderDirectory = root / "Shader";
	const std::filesystem::path shaderPath = shaderDirectory / "Large.spv";
	std::filesystem::create_directories(shaderDirectory);
	{
		std::ofstream stream(shaderPath, std::ios::binary);
		stream.seekp((32 * 1024 * 1024) - 1);
		stream.put('\0');
	}

	std::atomic<size_t> callbackCount = 0;
	manager.AddReloadCallback([&callbackCount](AssetType, UUID)
							  { ++callbackCount; });
	manager.SetAssetRoot(root);
	const AssetHandle pending = manager.GetAsset(AssetType::Shader, shaderPath.filename());
	ASSERT_TRUE(pending.ID.IsValid());

	manager.Shutdown();
	const size_t callbacksAtShutdown = callbackCount.load();
	std::this_thread::sleep_for(std::chrono::milliseconds(20));

	EXPECT_FALSE(manager.IsInitialized());
	EXPECT_FALSE(manager.IsAssetLoaded(pending.ID));
	EXPECT_EQ(callbackCount.load(), callbacksAtShutdown);
	std::filesystem::remove_all(root);
}

TEST_F(AssetManagerTests, HotReloadKeepsExistingHandleValid)
{
	auto& manager = AssetManager::Get();
	const auto root = std::filesystem::temp_directory_path() / ("MixtureHotReloadHandle-" + std::to_string(static_cast<uint64_t>(UUID())));
	const auto shaderDir = root / "Shader";
	const auto shaderPath = shaderDir / "Stable.spv";
	std::filesystem::create_directories(shaderDir);
	{
		std::ofstream stream(shaderPath, std::ios::binary);
		const std::array<char, 4> bytes{3, 2, 35, 7};
		stream.write(bytes.data(), bytes.size());
	}

	manager.SetAssetRoot(root);
	const auto pending = manager.GetAsset(AssetType::Shader, shaderPath.filename());
	ASSERT_TRUE(pending.ID.IsValid());
	manager.WaitForIdle();
	const auto handle = manager.GetAsset(AssetType::Shader, shaderPath.filename());
	ASSERT_NE(handle.Magic, 0u);
	auto initial = manager.GetResource<ShaderAsset>(handle);
	ASSERT_TRUE(initial);
	ASSERT_EQ(initial->GetBufferSize(), 4u);

	std::this_thread::sleep_for(std::chrono::milliseconds(600));
	{
		std::ofstream stream(shaderPath, std::ios::binary | std::ios::trunc);
		const std::array<char, 8> bytes{3, 2, 35, 7, 1, 0, 0, 0};
		stream.write(bytes.data(), bytes.size());
	}
	std::this_thread::sleep_for(std::chrono::milliseconds(650));
	manager.WaitForIdle();

	auto reloaded = manager.GetResource<ShaderAsset>(handle);
	ASSERT_TRUE(reloaded);
	EXPECT_EQ(reloaded->GetBufferSize(), 8u);
	manager.Shutdown();
	std::filesystem::remove_all(root);
}

TEST_F(AssetManagerTests, ConcurrentRequestsShareOneCacheEntry)
{
	AssetManager& manager = AssetManager::Get();
	const std::filesystem::path root = std::filesystem::temp_directory_path() / ("MixtureAssetCache-" + std::to_string(static_cast<uint64_t>(UUID())));
	const std::filesystem::path shaderDirectory = root / "Shader";
	const std::filesystem::path shaderPath = shaderDirectory / "Shared.spv";
	std::filesystem::create_directories(shaderDirectory);
	{
		const std::array<char, 4> bytecode{0x03, 0x02, 0x23, 0x07};
		std::ofstream stream(shaderPath, std::ios::binary);
		stream.write(bytecode.data(), static_cast<std::streamsize>(bytecode.size()));
	}
	AssetMetadata metadata;
	metadata.ID = UUID();
	metadata.Type = AssetType::Shader;
	metadata.FilePath = shaderPath;
	AssetSerializer::WriteMetadata(metadata);

	manager.SetAssetRoot(root);
	std::array<AssetHandle, 16> handles;
	std::vector<std::thread> workers;
	for (auto& handle : handles)
		workers.emplace_back([&manager, &handle, &shaderPath]()
							 { handle = manager.GetAsset(AssetType::Shader, shaderPath.filename()); });
	for (auto& worker : workers)
		worker.join();

	for (const AssetHandle handle : handles)
		EXPECT_EQ(handle.ID, metadata.ID);
	manager.WaitForIdle();
	EXPECT_TRUE(manager.IsAssetLoaded(metadata.ID));

	manager.Shutdown();
	std::filesystem::remove_all(root);
}

TEST_F(AssetManagerTests, RejectsPathsOutsideAssetTypeRoot)
{
	AssetManager& manager = AssetManager::Get();
	const std::filesystem::path root = std::filesystem::temp_directory_path() / ("MixtureAssetBoundary-" + std::to_string(static_cast<uint64_t>(UUID())));
	const std::filesystem::path outside = root.parent_path() / (root.filename().string() + "-outside.spv");
	std::filesystem::create_directories(root / "Shader");
	{
		std::ofstream stream(outside, std::ios::binary);
		stream << "outside";
	}

	manager.SetAssetRoot(root);
	EXPECT_FALSE(manager.GetAsset(AssetType::Shader, outside));
	EXPECT_FALSE(manager.GetAsset(AssetType::Shader, "../../" + outside.filename().string()));

	manager.Shutdown();
	std::filesystem::remove_all(root);
	std::filesystem::remove(outside);
}

TEST_F(AssetManagerTests, RejectsSymlinkEscapesWhenSupported)
{
	AssetManager& manager = AssetManager::Get();
	const std::filesystem::path root = std::filesystem::temp_directory_path() / ("MixtureAssetSymlink-" + std::to_string(static_cast<uint64_t>(UUID())));
	const std::filesystem::path outside = root.parent_path() / (root.filename().string() + "-outside.spv");
	const std::filesystem::path link = root / "Shader" / "Escaped.spv";
	std::filesystem::create_directories(root / "Shader");
	{
		std::ofstream stream(outside, std::ios::binary);
		stream << "outside";
	}
	std::error_code error;
	std::filesystem::create_symlink(outside, link, error);
	if (error)
	{
		std::filesystem::remove_all(root);
		std::filesystem::remove(outside);
		GTEST_SKIP() << "Symbolic links are unavailable: " << error.message();
	}

	manager.SetAssetRoot(root);
	EXPECT_FALSE(manager.GetAsset(AssetType::Shader, link.filename()));

	manager.Shutdown();
	std::filesystem::remove_all(root);
	std::filesystem::remove(outside);
}

TEST_F(AssetManagerTests, SteadyStateLookupAvoidsMetadataFileAccess)
{
	AssetManager& manager = AssetManager::Get();
	const std::filesystem::path root = std::filesystem::temp_directory_path() / ("MixtureAssetLookup-" + std::to_string(static_cast<uint64_t>(UUID())));
	const std::filesystem::path shaderDirectory = root / "Shader";
	const std::filesystem::path shaderPath = shaderDirectory / "Cached.spv";
	std::filesystem::create_directories(shaderDirectory);
	{
		const std::array<char, 4> bytecode{0x03, 0x02, 0x23, 0x07};
		std::ofstream stream(shaderPath, std::ios::binary);
		stream.write(bytecode.data(), static_cast<std::streamsize>(bytecode.size()));
	}

	manager.SetAssetRoot(root);
	manager.GetAsset(AssetType::Shader, shaderPath.filename());
	manager.WaitForIdle();
	const uint64_t coldPathAccesses = manager.GetMetadataFileAccessCount();
	ASSERT_GT(coldPathAccesses, 0u);

	for (int frame = 0; frame < 1000; ++frame)
		EXPECT_TRUE(manager.GetAsset(AssetType::Shader, shaderPath.filename()));
	EXPECT_EQ(manager.GetMetadataFileAccessCount(), coldPathAccesses);

	manager.Shutdown();
	std::filesystem::remove_all(root);
}

// --- AssetSerializer Metadata Tests ---

TEST(AssetSerializerTests, PublishesSidecarsByReplacement)
{
	const auto root = std::filesystem::temp_directory_path() / ("MixturePublish-" + std::to_string(static_cast<uint64_t>(UUID())));
	ASSERT_TRUE(std::filesystem::create_directory(root));
	const auto path = root / "asset";
	const auto sidecar = root / "asset.meta";
	ASSERT_TRUE(AssetSerializer::WriteMetadata({UUID(42), AssetType::Texture, path}));
	// A hard link keeps an independent view of the previously published file.
	std::filesystem::create_hard_link(sidecar, root / "snapshot.meta");
	ASSERT_TRUE(AssetSerializer::WriteMetadata({UUID(43), AssetType::Texture, path}));
	AssetMetadata result;
	ASSERT_TRUE(AssetSerializer::TryLoadMetadata(root / "snapshot", result));
	EXPECT_EQ(result.ID, UUID(42));
	ASSERT_TRUE(AssetSerializer::TryLoadMetadata(path, result));
	EXPECT_EQ(result.ID, UUID(43));
	std::filesystem::remove(sidecar);
	std::filesystem::create_directory(sidecar);
	EXPECT_FALSE(AssetSerializer::WriteMetadata({UUID(44), AssetType::Texture, path}));
	EXPECT_TRUE(std::filesystem::is_directory(sidecar));
	EXPECT_EQ(std::distance(std::filesystem::directory_iterator(root), std::filesystem::directory_iterator{}), 2);
	std::filesystem::remove_all(root);
}

TEST(AssetSerializerTests, MetadataRoundTrip)
{
	AssetMetadata metadata;
	metadata.ID = UUID(); // Generates random
	metadata.Type = AssetType::Texture;
	metadata.FilePath = "Assets/Test.png";

	std::filesystem::path metaPath = "Assets/Test.png.meta";

	// Ensure directory exists if needed (here we assume current dir is writable or Assets/ exists)
	// Actually, let's use a temp path
	std::filesystem::path tempPath = std::filesystem::temp_directory_path() / "MixtureTest.png";
	metadata.FilePath = tempPath;

	// Write
	AssetSerializer::WriteMetadata(metadata);

	std::filesystem::path metaFile = tempPath;
	metaFile += ".meta";

	EXPECT_TRUE(std::filesystem::exists(metaFile));

	// Read
	AssetMetadata readMetadata;
	bool success = AssetSerializer::TryLoadMetadata(tempPath, readMetadata);
	EXPECT_TRUE(success);
	EXPECT_EQ(readMetadata.ID, metadata.ID);
	EXPECT_EQ(readMetadata.Type, metadata.Type);

	// Cleanup
	if (std::filesystem::exists(metaFile))
		std::filesystem::remove(metaFile);
}

TEST(AssetSerializerTests, ResolveMetadataDoesNotOverlapSidecarWrites)
{
	const auto assetPath = std::filesystem::temp_directory_path() / ("MixtureMetadataLock-" + std::to_string(static_cast<uint64_t>(UUID())) + ".spv");
	{
		std::ofstream asset(assetPath, std::ios::binary);
		asset << "shader";
	}
	AssetMetadata first{UUID(), AssetType::Shader, assetPath};
	AssetMetadata second{UUID(), AssetType::Shader, assetPath};
	ASSERT_TRUE(AssetSerializer::WriteMetadata(first));

	std::atomic<bool> start = false;
	std::atomic<int> failures = 0;
	std::thread writer([&]
					   {
        while (!start.load()) std::this_thread::yield();
        for (int i = 0; i < 2000; ++i)
            if (!AssetSerializer::WriteMetadata((i & 1) ? first : second)) ++failures; });
	std::thread reader([&]
					   {
        while (!start.load()) std::this_thread::yield();
        for (int i = 0; i < 2000; ++i)
        {
            AssetMetadata resolved;
            const bool success = (i & 1) ? AssetSerializer::TryLoadMetadata(assetPath, resolved)
                : AssetSerializer::ResolveMetadata(assetPath, AssetType::Shader, resolved);
            if (!success || (resolved.ID != first.ID && resolved.ID != second.ID))
                ++failures;
        } });
	start.store(true);
	writer.join();
	reader.join();
	EXPECT_EQ(failures.load(), 0);
	std::filesystem::remove(assetPath);
	std::filesystem::remove(std::filesystem::path(assetPath.string() + ".meta"));
}

TEST(AssetSerializerTests, LegacyNumericRecordsSurviveFailedDecoding)
{
	const auto path = std::filesystem::temp_directory_path() / ("MixtureLegacy-" + std::to_string(static_cast<uint64_t>(UUID())));
	const auto sidecar = path.string() + ".meta";
	std::ofstream(sidecar, std::ios::binary) << "GUID=42\r\nType=1";
	AssetMetadata metadata;
	ASSERT_TRUE(AssetSerializer::TryLoadMetadata(path, metadata));
	EXPECT_EQ(metadata.Type, AssetType::Texture);
	EXPECT_EQ(metadata.ID, UUID(42));
	std::ofstream(sidecar) << "GUID=43\nType=2\n"
						   << std::string(4097, 'x');
	EXPECT_FALSE(AssetSerializer::TryLoadMetadata(path, metadata));
	EXPECT_EQ(metadata.Type, AssetType::Texture);
	EXPECT_EQ(metadata.ID, UUID(42));
	ASSERT_TRUE(AssetSerializer::WriteMetadata(metadata));
	std::ifstream input(sidecar);
	std::string line;
	std::getline(input, line);
	EXPECT_EQ(line, "GUID=42");
	std::getline(input, line);
	EXPECT_EQ(line, "Type=1");
	input.close();
	std::filesystem::remove(sidecar);
}

TEST(AssetSerializerTests, RejectsMalformedMissingAndOutOfRangeMetadata)
{
	const std::filesystem::path assetPath = std::filesystem::temp_directory_path() / ("MixtureInvalidMetadata-" + std::to_string(static_cast<uint64_t>(UUID())));
	const std::filesystem::path metadataPath = assetPath.string() + ".meta";
	AssetMetadata metadata;

	{
		std::ofstream stream(metadataPath);
		stream << "GUID=not-a-number\nType=1\n";
	}
	EXPECT_FALSE(AssetSerializer::TryLoadMetadata(assetPath, metadata));

	{
		std::ofstream stream(metadataPath);
		stream << "GUID=42\n";
	}
	EXPECT_FALSE(AssetSerializer::TryLoadMetadata(assetPath, metadata));

	{
		std::ofstream stream(metadataPath);
		stream << "GUID=42\nType=255\n";
	}
	EXPECT_FALSE(AssetSerializer::TryLoadMetadata(assetPath, metadata));

	{
		std::ofstream stream(metadataPath);
		stream << "GUID=42\nGUID=43\nType=1\n";
	}
	EXPECT_FALSE(AssetSerializer::TryLoadMetadata(assetPath, metadata));
	std::filesystem::remove(metadataPath);
}

TEST(FileStreamReaderTests, ReportsCompleteAndFailedReads)
{
	const std::filesystem::path path = std::filesystem::temp_directory_path() / ("MixtureFileReader-" + std::to_string(static_cast<uint64_t>(UUID())));
	{
		std::ofstream stream(path, std::ios::binary);
		stream << "abcd";
	}

	Vector<char> data;
	{
		FileStreamReader bounded(path);
		EXPECT_EQ(bounded.ReadLine(3).error(), std::errc::message_size);
		FileStreamReader truncated(path);
		char bytes[5];
		EXPECT_FALSE(truncated.ReadRaw(bytes, sizeof(bytes)));
		FileStreamReader reader(path);
		EXPECT_EQ(reader.GetFileSize(), 4u);
		EXPECT_TRUE(reader.ReadBuffer(data));
		EXPECT_EQ(data, (Vector<char>{'a', 'b', 'c', 'd'}));

		FileStreamReader missing(path.string() + ".missing");
		EXPECT_EQ(missing.GetFileSize(), 0u);
		EXPECT_FALSE(missing.ReadBuffer(data));
	}
	std::filesystem::remove(path);
}

// --- Asset Types Tests ---

TEST(AssetTypeTests, TextureAsset)
{
	UUID id;
	std::vector<uint8_t> data = {255, 0, 0, 255}; // Red pixel
	TextureAsset texture(id, "TestTex", 1, 1, RHI::Format::R8G8B8A8_UNORM, data);

	EXPECT_EQ(texture.GetID(), id);
	EXPECT_EQ(texture.GetName(), "TestTex");
	EXPECT_EQ(texture.GetWidth(), 1);
	EXPECT_EQ(texture.GetHeight(), 1);
	EXPECT_EQ(texture.GetFormat(), RHI::Format::R8G8B8A8_UNORM);
	EXPECT_EQ(texture.GetDataSize(), 4);

	// Check const void* access
	const uint8_t* ptr = static_cast<const uint8_t*>(texture.GetData());
	EXPECT_EQ(ptr[0], 255);
}

TEST(AssetTypeTests, ShaderAsset)
{
	UUID id;
	std::vector<uint8_t> bytecode = {0xDE, 0xAD, 0xBE, 0xEF};
	ShaderAsset shader(id, "TestShader", bytecode, {});

	EXPECT_EQ(shader.GetID(), id);
	EXPECT_EQ(shader.GetName(), "TestShader");
	EXPECT_TRUE(shader.IsValid());
	EXPECT_EQ(shader.GetBufferSize(), 4);

	const uint8_t* ptr = static_cast<const uint8_t*>(shader.GetBufferPointer());
	EXPECT_EQ(ptr[0], 0xDE);
}

// --- Shader Compiler Tests ---

TEST_F(AssetManagerTests, ShaderCompilerProducesValidOutputWhenAvailable)
{
	if (!ShaderCompiler::IsAvailable())
		GTEST_SKIP() << "Slang runtime is unavailable";

	AssetManager::Get().SetGraphicsAPI(RHI::GraphicsAPI::Vulkan);
	std::string source = R"(
        [shader("vertex")]
        float4 main(float4 position : POSITION) : SV_Position { return position; }
    )";

	const auto result = ShaderCompiler::CompileDetailed(source);
	ASSERT_TRUE(result.Succeeded()) << result.Diagnostics;
	const auto& spirv = result.Bytecode;
	ASSERT_EQ(spirv.size() % sizeof(uint32_t), 0u);
	uint32_t magic = 0;
	std::memcpy(&magic, spirv.data(), sizeof(magic));
	EXPECT_EQ(magic, 0x07230203u);

	const auto& reflection = result.Reflection;
	ASSERT_TRUE(reflection.EntryPoints.contains(RHI::ShaderStage::Vertex));
	EXPECT_EQ(reflection.EntryPoints.at(RHI::ShaderStage::Vertex), "main");
}

TEST_F(AssetManagerTests, ShaderCompilerProducesVulkanAndD3D12Bytecode)
{
	if (!ShaderCompiler::IsAvailable())
		GTEST_SKIP() << "Slang runtime is unavailable";

	const std::string source = R"(
        [shader("compute")]
        [numthreads(1, 1, 1)]
        void main(uint3 dispatchThreadID : SV_DispatchThreadID) {}
    )";

	for (const RHI::GraphicsAPI api : {
			 RHI::GraphicsAPI::Vulkan,
			 RHI::GraphicsAPI::D3D12,
		 })
	{
		const auto result = ShaderCompiler::CompileDetailed(source, api);
		ASSERT_TRUE(result.Succeeded()) << "API " << static_cast<int>(api) << ": " << result.Diagnostics;
		EXPECT_FALSE(result.Bytecode.empty());
	}
}

TEST_F(AssetManagerTests, ShaderCompilerProducesMetalSourceAndReflection)
{
	if (!ShaderCompiler::IsAvailable())
		GTEST_SKIP() << "Slang runtime is unavailable";

	const auto result = ShaderCompiler::CompileDetailed(R"(
        [shader("compute")]
        [numthreads(1, 1, 1)]
        void main(uint3 dispatchThreadID : SV_DispatchThreadID) {}
    )",
														RHI::GraphicsAPI::Metal);

	ASSERT_TRUE(result.Succeeded()) << result.Diagnostics;
	EXPECT_TRUE(result.Reflection.EntryPoints.contains(RHI::ShaderStage::Compute));
}

TEST(ShaderCompilerTests, RejectsCompilationWithoutATargetAPI)
{
	const auto result = ShaderCompiler::CompileDetailed("[shader(\"compute\")] void main() {}", RHI::GraphicsAPI::None);
	EXPECT_FALSE(result.Succeeded());
	EXPECT_TRUE(result.Bytecode.empty());
	EXPECT_EQ(result.Diagnostics, "No valid RHI::GraphicsAPI was selected");
}

TEST(ShaderReflectorTests, MissingProgramLayoutReturnsEmptyReflection)
{
	const auto reflection = SlangShaderReflector{}.Reflect(nullptr);
	EXPECT_TRUE(reflection.EntryPoints.empty());
	EXPECT_TRUE(reflection.InputAttributes.empty());
	EXPECT_TRUE(reflection.UniformBuffers.empty());
}

TEST_F(AssetManagerTests, ShaderCompilerPropagatesFailure)
{
	const auto result = ShaderCompiler::CompileDetailed("this is not valid HLSL");
	EXPECT_FALSE(result.Succeeded());
	EXPECT_TRUE(result.Bytecode.empty());
	EXPECT_FALSE(result.Diagnostics.empty());
}

TEST(ShaderCompilerTests, MetalRetainsLogicalSetsAndDistinctNativeSlots)
{
	if (!ShaderCompiler::IsAvailable())
		GTEST_SKIP() << "Slang unavailable";
	const auto result = ShaderCompiler::CompileDetailed(R"(
        struct Data { float4 value; };
        [[vk::binding(0,0)]] ConstantBuffer<Data> camera;
        [[vk::binding(0,1)]] ConstantBuffer<Data> material;
        [[vk::binding(2,1)]] ConstantBuffer<Data> lights;
        [[vk::binding(3,1)]] Texture2D<float4> image;
        [shader("pixel")] float4 shade() : SV_Target {
            return camera.value + material.value + lights.value + image.Load(int3(0,0,0));
        }
    )",
														RHI::GraphicsAPI::Metal);
	ASSERT_TRUE(result.Succeeded()) << result.Diagnostics;
	const auto& buffers = result.Reflection.UniformBuffers;
	ASSERT_EQ(buffers.size(), 3u);
	EXPECT_EQ(buffers[0].Set, 0u);
	EXPECT_EQ(buffers[1].Set, 1u);
	EXPECT_EQ(buffers[1].Binding, 0u);
	EXPECT_EQ(buffers[2].Set, 1u);
	EXPECT_EQ(buffers[2].Binding, 2u);
	for (const auto& resource : buffers)
		ASSERT_TRUE(resource.NativeBinding.has_value());
	EXPECT_NE(buffers[0].NativeBinding, buffers[1].NativeBinding);
	EXPECT_NE(buffers[0].NativeBinding, buffers[2].NativeBinding);
	EXPECT_NE(buffers[1].NativeBinding, buffers[2].NativeBinding);
	ASSERT_EQ(result.Reflection.Textures.size(), 1u);
	EXPECT_EQ(result.Reflection.Textures.front().Set, 1u);
	EXPECT_EQ(result.Reflection.Textures.front().Binding, 3u);
}

TEST(AssetSerializerTests, ConcurrentFirstLoadAndRenamePreserveSidecarIdentity)
{
	const auto root = std::filesystem::temp_directory_path() / std::to_string(static_cast<uint64_t>(UUID()));
	std::filesystem::create_directories(root);
	const auto path = root / "start.slang";
	std::ofstream(path) << "source";
	std::array<AssetMetadata, 8> results;
	std::vector<std::thread> requests;
	for (auto& result : results)
		requests.emplace_back([&path, &result]
							  { EXPECT_TRUE(AssetSerializer::ResolveMetadata(path, AssetType::Shader, result)); });
	for (auto& request : requests)
		request.join();
	EXPECT_TRUE(results.front().ID.IsValid());
	for (const auto& result : results)
		EXPECT_EQ(result.ID, results.front().ID);

	const auto moved = root / "moved.slang";
	std::filesystem::rename(path, moved);
	std::filesystem::rename(path.string() + ".meta", moved.string() + ".meta");
	AssetMetadata restored;
	EXPECT_TRUE(AssetSerializer::ResolveMetadata(moved, AssetType::Shader, restored));
	EXPECT_EQ(restored.ID, results.front().ID);
	EXPECT_EQ(restored.FilePath, moved);
	std::filesystem::remove_all(root);
}

TEST(AssetExecutorTests, DrainAcceptedJobsAndRejectLateWork)
{
	auto executor = IAssetExecutor::Create();
	std::atomic<int> completed = 0;
	for (int i = 0; i < 32; ++i)
		ASSERT_TRUE(executor->Submit([&]
									 { ++completed; }));
	executor->Shutdown();
	EXPECT_EQ(completed.load(), 32);
	EXPECT_FALSE(executor->Submit([] {}));
	executor->WaitForIdle();
}

TEST(AssetExecutorTests, SubmitUploadsBeforePublication)
{
    const auto root = std::filesystem::temp_directory_path() / std::to_string(static_cast<uint64_t>(UUID()));
    std::filesystem::create_directories(root / "Shader");
    const auto file = root / "Shader/Submit.spv";
    std::ofstream(file) << "candidate";
    AssetManager manager;
    manager.Init();
    manager.SetAssetRoot(root);
    bool reject = true, submitted = false, committed = false, notified = false;
    manager.SetUploadSubmission([&]
    {
        if (reject)
            throw std::runtime_error("submission failed");
        submitted = true;
    });
    manager.SetUploader(AssetType::Shader, [&](const Ref<IAsset>&) -> AssetManager::CommitUpload
    {
        return [&]
        {
            EXPECT_TRUE(submitted);
            committed = true;
        };
    });
    const auto callback = manager.AddReloadCallback([&](AssetType, UUID)
    {
        EXPECT_TRUE(committed);
        notified = true;
    });
    const auto first = manager.GetAsset(AssetType::Shader, file.filename());
    manager.WaitForIdle();
    manager.DispatchReloadCallbacks();
    EXPECT_FALSE(committed);
    EXPECT_FALSE(notified);
    EXPECT_FALSE(manager.IsAssetLoaded(first.ID));
    reject = false;
    EXPECT_EQ(manager.GetAsset(AssetType::Shader, file.filename()).ID, first.ID);
    manager.WaitForIdle();
    manager.DispatchReloadCallbacks();
    EXPECT_TRUE(notified);
    EXPECT_TRUE(manager.RemoveReloadCallback(callback));
    manager.Shutdown();
    std::filesystem::remove_all(root);
}

TEST(AssetExecutorTests, CancellationAndFailedReadsAllowRetryWithoutPublishingStaleJobs)
{
	struct ManualExecutor final : IAssetExecutor
	{
		std::queue<Job> jobs;
		bool stopped = false;

		bool Submit(Job job) override
		{
			if (stopped)
				return false;
			jobs.push(std::move(job));
			return true;
		}

		void WaitForIdle() override
		{
			while (!jobs.empty())
			{
				auto job = std::move(jobs.front());
				jobs.pop();
				job();
			}
		}

		void Shutdown() override
		{
			stopped = true;
			WaitForIdle();
		}
	};

	const auto root = std::filesystem::temp_directory_path() / std::to_string(static_cast<uint64_t>(UUID()));
	std::filesystem::create_directories(root / "Shader");
	const auto file = root / "Shader/Retry.spv";
	std::ofstream(file) << "first";
	auto executor = CreateScope<ManualExecutor>();
	auto* queue = executor.get();
	AssetManager manager;
	manager.Init(std::move(executor));
	manager.SetAssetRoot(root);
	int published = 0;
	AssetManager::ReloadCallbackHandle self = 0;
	self = manager.AddReloadCallback([&](AssetType, UUID)
									 {
        ++published;
        EXPECT_TRUE(manager.RemoveReloadCallback(self)); });
	const auto removed = manager.AddReloadCallback([](AssetType, UUID)
												   { ADD_FAILURE(); });
	const auto request = [&]
	{ return manager.GetAsset(AssetType::Shader, file.filename()); };
	const auto first = request();
	ASSERT_TRUE(first.ID.IsValid());
	EXPECT_EQ(request().ID, first.ID);
	ASSERT_EQ(queue->jobs.size(), 1u);
	EXPECT_TRUE(manager.CancelLoad(first.ID));
	EXPECT_FALSE(manager.CancelLoad(first.ID));
	EXPECT_EQ(request().ID, first.ID);
	ASSERT_EQ(queue->jobs.size(), 2u);
	queue->jobs.front()();
	queue->jobs.pop();
	EXPECT_FALSE(manager.IsAssetLoaded(first.ID));
	EXPECT_EQ(request().ID, first.ID);
	EXPECT_EQ(queue->jobs.size(), 1u);
	std::ofstream(file, std::ios::trunc).close();
    auto demand = manager.RequestAsset(first.ID);
    manager.PublishPending();
    ASSERT_TRUE(manager.QueryResidency(first.ID).Pending);
    queue->WaitForIdle();
    std::ofstream(file) << "repaired";
    auto repaired = manager.RequestAsset(first.ID);
    manager.PublishPending();
    EXPECT_EQ(demand.Status(), ResidencyStatus::Failed);
    EXPECT_EQ(repaired.Status(), ResidencyStatus::Pending);
    ASSERT_EQ(queue->jobs.size(), 1u);
    manager.WaitForIdle();
    EXPECT_EQ(demand.Status(), ResidencyStatus::Failed);
    EXPECT_EQ(repaired.Status(), ResidencyStatus::Published);
    manager.CancelRequest(repaired);
    manager.CancelRequest(demand);
    manager.SetCacheSize(0);
    manager.WaitForIdle();
	EXPECT_EQ(published, 0);
	EXPECT_FALSE(manager.IsAssetLoaded(first.ID));
	std::ofstream(file) << "second";
	manager.SetMemoryLimits(1024 * 1024, 1);
	request();
	manager.WaitForIdle();
	EXPECT_FALSE(manager.IsAssetLoaded(first.ID));
	EXPECT_EQ(manager.GetMemoryUsage().Pending, 0u);
	manager.SetMemoryLimits(1024 * 1024, 1024 * 1024);
	EXPECT_EQ(request().ID, first.ID);
	queue->WaitForIdle();
	EXPECT_FALSE(manager.IsAssetLoaded(first.ID));
	EXPECT_GT(manager.GetMemoryUsage().Pending, 0u);

	// Cancel and retry while the original upload is preparing its commit.
	int commits = 0;
	bool retry = true;
	manager.SetUploader(AssetType::Shader, [&](const Ref<IAsset>& asset) -> AssetManager::CommitUpload
						{
        EXPECT_EQ(asset->GetMemoryUsage(), manager.GetMemoryUsage().Pending);
        if (retry)
        {
            retry = false;
            EXPECT_TRUE(manager.CancelLoad(first.ID));
            manager.SetUploader(AssetType::Shader,
                [&](const Ref<IAsset>&) -> AssetManager::CommitUpload {
                    return [&] { ++commits; };
                });
            request();
        }
        return [&] { ++commits; }; });
	manager.PublishPending();
	EXPECT_EQ(commits, 0);
	EXPECT_FALSE(manager.IsAssetLoaded(first.ID));
	manager.WaitForIdle();
	EXPECT_EQ(commits, 1);
	EXPECT_EQ(manager.GetMemoryUsage().Pending, 0u);
	EXPECT_EQ(published, 0);
	EXPECT_TRUE(manager.RemoveReloadCallback(removed));
	manager.DispatchReloadCallbacks();
	EXPECT_EQ(published, 1);
	EXPECT_TRUE(manager.IsAssetLoaded(first.ID));
	EXPECT_FALSE(manager.CancelLoad(first.ID));
	auto retained = manager.GetResource<ShaderAsset>(request());
	ASSERT_TRUE(retained);
	EXPECT_EQ(manager.GetMemoryUsage().Resident, retained->GetMemoryUsage());
	manager.SetMemoryLimits(0, 0);
	EXPECT_EQ(manager.GetMemoryUsage().Resident, 0u);
	EXPECT_FALSE(manager.IsAssetLoaded(first.ID));
	EXPECT_EQ(retained->GetBufferSize(), 6u);
	manager.Shutdown();
	std::filesystem::remove_all(root);
}

using namespace Mixture::RuntimeFixtures;

namespace
{
    void WriteSurfaceShader(const std::filesystem::path& root, std::string_view field = "float")
    {
        std::filesystem::create_directories(root / "Shader");
        const auto path = root / "Shader/test.slang";
        std::ofstream(path) << "struct Data { float4 color; float metallic; " << field << R"( roughness; float2 tiling; };
            [[vk::binding(0, 1)]] ConstantBuffer<Data> u_Material;
            [shader("fragment")] float4 main() : SV_Target { return float4(u_Material.roughness); })";
        EXPECT_TRUE(AssetSerializer::WriteMetadata({101, AssetType::Shader, path}));
    }

    struct SurfaceRoot
    {
        std::filesystem::path Path = std::filesystem::temp_directory_path() / std::to_string(uint64_t(UUID()));
        SurfaceRoot()
        {
            AssetManager::Get().SetGraphicsAPI(RHI::GraphicsAPI::Vulkan);
            WriteSurfaceShader(Path);
            std::filesystem::create_directories(Path / "Material");
            for (uint64_t id : {41, 42})
            {
                const auto path = Path / "Material" / std::to_string(id);
                std::ofstream(path) << Surface;
                EXPECT_TRUE(AssetSerializer::WriteMetadata({id, AssetType::Material, path}));
            }
        }
        ~SurfaceRoot()
        {
            AssetManager::Get().Shutdown();
            std::filesystem::remove_all(Path);
        }
    };
}

TEST_F(AssetManagerTests, Diamond)
{
    SurfaceRoot root;
    std::filesystem::create_directories(root.Path / "Texture");
    const auto image = root.Path / "Texture/a.ppm";
    std::ofstream(image, std::ios::binary) << "P6\n1 1\n255\nabc";
    ASSERT_TRUE(AssetSerializer::WriteMetadata({102, AssetType::Texture, image}));
    auto& manager = AssetManager::Get();
    manager.SetAssetRoot(root.Path);
    int loads = 0;
    manager.SetUploader(AssetType::Texture, [&](const Ref<IAsset>&) { ++loads; return [] {}; });
    auto first = manager.RequestAsset(41, 2);
    auto second = manager.RequestAsset(42, 9);
    manager.WaitForIdle();
    EXPECT_EQ(loads, 1);
    EXPECT_EQ(manager.QueryResidency(102).Priority, 9u);
    for (uint64_t id : {41, 42})
    {
        auto material = std::dynamic_pointer_cast<const Material>(manager.QueryResidency(id).Pin);
        ASSERT_TRUE(material);
        EXPECT_EQ(material->Bindings().Texture, manager.QueryResidency(102).Pin);
    }
    manager.CancelRequest(second);
    manager.PublishPending();
    EXPECT_EQ(manager.QueryResidency(102).Priority, 2u);
    manager.CancelRequest(first);
    manager.PublishPending();
    EXPECT_EQ(manager.QueryResidency(102).DemandCount, 0u);
}

TEST(AssetDependenciesTests, RequiredCycle)
{
    AssetDependencies graph;
    graph.Replace(1, 7, {{2, AssetType::Material}});
    graph.Replace(2, 8, {{3, AssetType::Material}});
    graph.Replace(3, 9, {{1, AssetType::Material}});
    EXPECT_EQ(graph.ResolveDependencies(1, 7).Cycle, (std::vector<UUID>{1, 2, 3, 1}));
    graph.Replace(3, 10, {{1, AssetType::Material, DependencyKind::Streaming},
                          {4, AssetType::Texture, DependencyKind::BuildOnly}});
    EXPECT_TRUE(graph.ResolveDependencies(1, 7).Cycle.empty());
    EXPECT_TRUE(graph.Dependents(4).empty());
    EXPECT_EQ(graph.ResolveDependencies(3, 9).Revision, 0u);
    EXPECT_TRUE(graph.Dependents(1).contains(3));
    graph.Replace(3, 11, {});
    EXPECT_TRUE(graph.Dependents(1).empty());
}

TEST_F(AssetManagerTests, OptionalMissing)
{
    SurfaceRoot root;
    auto& manager = AssetManager::Get();
    manager.SetAssetRoot(root.Path);
    auto ticket = manager.RequestAsset(42);
    manager.WaitForIdle();
    auto material = std::dynamic_pointer_cast<const Material>(manager.QueryResidency(42).Pin);
    ASSERT_TRUE(material);
    ASSERT_TRUE(material->Bindings().Texture);
    EXPECT_FALSE(material->Bindings().Texture->GetID().IsValid());
    EXPECT_EQ(material->Bindings().Texture->GetWidth(), 1u);
}

TEST_F(AssetManagerTests, MissingRequiredRejectsMaterial)
{
    SurfaceRoot root;
    auto& manager = AssetManager::Get();
    manager.SetAssetRoot(root.Path);
    AssetRegistry::Get().UnregisterAsset(101);
    auto ticket = manager.RequestAsset(42);
    manager.WaitForIdle();
    EXPECT_EQ(ticket.Status(), ResidencyStatus::Failed);
    EXPECT_FALSE(manager.QueryResidency(42).Pin);
    EXPECT_EQ(manager.GetMemoryUsage().Pending, 0u);
}

TEST_F(AssetManagerTests, IncompatibleReflection)
{
    SurfaceRoot root;
    auto& manager = AssetManager::Get();
    manager.SetAssetRoot(root.Path);
    auto first = manager.RequestAsset(41);
    auto second = manager.RequestAsset(42);
    manager.WaitForIdle();
    const auto prior = manager.QueryResidency(101);
    ASSERT_TRUE(prior.Pin);
    int preparations = 0;
    manager.SetUploader(AssetType::Shader, [&](const Ref<IAsset>&) -> AssetManager::CommitUpload
    {
        ++preparations;
        return {};
    });
    WriteSurfaceShader(root.Path, "uint");
    ASSERT_TRUE(manager.ReloadAsset(101));
    manager.WaitForIdle();
    EXPECT_EQ(preparations, 0);
    EXPECT_EQ(manager.QueryResidency(101).Pin, prior.Pin);

    // A compatible reflection can still fail pipeline preparation.
    WriteSurfaceShader(root.Path);
    ASSERT_TRUE(manager.ReloadAsset(101));
    manager.WaitForIdle();
    EXPECT_GT(preparations, 0);
    EXPECT_EQ(manager.QueryResidency(101).Pin, prior.Pin);
    for (uint64_t id : {41, 42})
    {
        auto material = std::dynamic_pointer_cast<const Material>(manager.QueryResidency(id).Pin);
        ASSERT_TRUE(material);
        EXPECT_EQ(material->Bindings().Shader, prior.Pin);
    }
    const auto frozen = manager.PinResident(41);
    const auto snapshot = manager.QueryResidency(42);
    manager.SetUploader(AssetType::Shader, {});
    ASSERT_TRUE(manager.ReloadAsset(101));
    manager.WaitForIdle();
    EXPECT_NE(manager.QueryResidency(101).Pin, prior.Pin);
    EXPECT_EQ(frozen.Bindings.Shader, prior.Pin);
    EXPECT_EQ(snapshot.Bindings.Shader, prior.Pin);
    EXPECT_EQ(manager.PinResident(41).Bindings.Shader, manager.QueryResidency(101).Pin);
    EXPECT_EQ(manager.QueryResidency(42).Bindings.Shader, manager.QueryResidency(101).Pin);
    EXPECT_GT(manager.PinResident(41).Revision, frozen.Revision);
    EXPECT_GT(manager.QueryResidency(42).Revision, snapshot.Revision);
    for (uint64_t id : {41, 42})
    {
        auto material = std::dynamic_pointer_cast<const Material>(manager.QueryResidency(id).Pin);
        ASSERT_TRUE(material);
        EXPECT_EQ(material->Bindings().Shader, manager.QueryResidency(101).Pin);
        EXPECT_EQ(material->GetRoughness(), 0.375f);
    }
}



TEST_F(AssetRegistryTests, RuntimeFixtureIdentities)
{
    EXPECT_EQ(static_cast<int>(AssetType::Texture), 1);
    EXPECT_EQ(static_cast<int>(AssetType::Mesh), 2);
    EXPECT_EQ(static_cast<int>(AssetType::Shader), 3);
    EXPECT_EQ(static_cast<int>(AssetType::Material), 4);
    EXPECT_EQ(static_cast<int>(AssetType::Scene), 5);
    const auto path = std::filesystem::temp_directory_path() / std::to_string(uint64_t(UUID()));
    const auto sidecar = path.string() + ".meta";
    std::ofstream(sidecar) << "GUID=42\nType=4\n";
    AssetMetadata metadata;
    ASSERT_TRUE(AssetSerializer::TryLoadMetadata(path, metadata));
    EXPECT_EQ(metadata.Type, AssetType::Material);
    EXPECT_EQ(metadata.ID, UUID(42));
    ASSERT_TRUE(AssetRegistry::Get().RegisterAsset(metadata));
    EXPECT_FALSE(AssetRegistry::Get().RegisterAsset({42, AssetType::Material, "other"}));
    std::ofstream(sidecar) << "GUID=0\nType=4\n";
    EXPECT_FALSE(AssetSerializer::TryLoadMetadata(path, metadata));
    std::filesystem::remove(sidecar);
}

TEST_F(AssetManagerTests, RuntimeFixtureRoundTrip)
{
    const auto root = std::filesystem::temp_directory_path() / std::to_string(uint64_t(UUID()));
    std::filesystem::create_directories(root / "Material");
    std::filesystem::create_directories(root / "Mesh");
    RuntimeAssetSerializer serializer;
    auto source = serializer.Load(FixtureBytes(Surface), {42, AssetType::Material, "surface"});
    auto overrideMaterial = std::dynamic_pointer_cast<RuntimeMaterial>(source);
    ASSERT_TRUE(overrideMaterial);
    overrideMaterial->SetRoughness(0.625f);
    AssetManager::Get().SetGraphicsAPI(RHI::GraphicsAPI::Vulkan);
    WriteSurfaceShader(root);
    serializer.Save(root / "Material/surface", source);
    std::ofstream(root / "Mesh/triangle") << Triangle;
    auto& manager = AssetManager::Get();
    manager.SetAssetRoot(root);
    ASSERT_TRUE(manager.GetAsset(AssetType::Material, "surface").ID.IsValid());
    ASSERT_TRUE(manager.GetAsset(AssetType::Mesh, "triangle").ID.IsValid());
    manager.WaitForIdle();
    auto material = manager.GetResource<RuntimeMaterial>(manager.GetAsset(AssetType::Material, "surface"));
    auto mesh = manager.GetResource<MeshAsset>(manager.GetAsset(AssetType::Mesh, "triangle"));
    ASSERT_TRUE(material);
    ASSERT_TRUE(mesh);
    EXPECT_EQ(material->Dependencies[0].ID, UUID(101));
    EXPECT_EQ(material->Dependencies[0].Type, AssetType::Shader);
    EXPECT_EQ(material->Dependencies[0].Kind, DependencyKind::Required);
    EXPECT_EQ(material->Dependencies[1].ID, UUID(102));
    EXPECT_EQ(material->Dependencies[1].Type, AssetType::Texture);
    EXPECT_EQ(material->Dependencies[1].Kind, DependencyKind::Optional);
    EXPECT_EQ(material->GetRoughness(), 0.625f);
    EXPECT_EQ(mesh->Indices[2], 2u);
    EXPECT_EQ(mesh->Vertices[2].Position[1], 1.f);
    EXPECT_EQ(mesh->Vertices[2].Normal[2], 1.f);
    EXPECT_EQ(mesh->Vertices[2].UV[0], 0.5f);
    manager.Shutdown();
    std::filesystem::remove_all(root);
}

TEST(AssetSerializerTests, RejectsInvalidRuntimeFixtures)
{
    RuntimeAssetSerializer serializer;
    for (auto text : {"Material 2 Shader 101 Texture 102 Roughness float 0.5",
                      "Material 1 Shader 0 Texture 102 Roughness float 0.5",
                      "Material 1 Texture 101 Shader 102 Roughness float 0.5",
                      "Material 1 Shader 101 Roughness float 0.5",
                      "Material 1 Shader 101 Texture 101 Roughness float 0.5",
                      "Material 1 Shader 101 Texture 102 Roughness int 1"})
        EXPECT_FALSE(serializer.Load(FixtureBytes(text), {42, AssetType::Material, "surface"})) << text;
    for (auto text : {std::string(Triangle).replace(7, 1, "999999999"),
                      std::string(Triangle).replace(Triangle.size() - 1, 1, "3"),
                      std::string(Triangle.substr(0, Triangle.size() - 1)),
                      std::string(Triangle) + " 0"})
        EXPECT_FALSE(serializer.Load(FixtureBytes(text), {43, AssetType::Mesh, "triangle"})) << text;
}

TEST_F(AssetManagerTests, SharedDemand)
{
    auto& assets = AssetManager::Get();
    const UUID id;
    const auto root = std::filesystem::temp_directory_path() / std::to_string(uint64_t(id));
    std::filesystem::create_directories(root / "Shader");
    std::ofstream(root / "Shader/a.spv", std::ios::binary).write("\x03\x02\x23\x07", 4);
    assets.SetAssetRoot(root);
    ASSERT_TRUE(AssetRegistry::Get().RegisterAsset({id, AssetType::Shader, "a.spv"}));
    auto first = assets.RequestAsset(id, 9);
    auto second = assets.RequestAsset(id, 1);
    std::thread worker([&] {
        assets.CancelRequest(first);
        assets.CancelRequest(first);
        assets.SetStreamingPriority(second, 4);
    });
    worker.join();
    EXPECT_EQ(first.Status(), ResidencyStatus::Pending);
    assets.WaitForIdle();
    EXPECT_EQ(first.Status(), ResidencyStatus::Cancelled);
    EXPECT_EQ(second.Status(), ResidencyStatus::Published);
    auto snapshot = assets.QueryResidency(id);
    EXPECT_EQ(snapshot.Priority, 4);
    EXPECT_EQ(snapshot.DemandCount, 1u);
    EXPECT_TRUE(snapshot.Active);
    EXPECT_TRUE(snapshot.Pin);
    EXPECT_GT(snapshot.Revision, 0u);
    assets.CancelRequest(second);
    assets.PublishPending();
    EXPECT_EQ(second.Status(), ResidencyStatus::Published);
    EXPECT_EQ(assets.QueryResidency(id).DemandCount, 0u);
    assets.Shutdown();
    std::filesystem::remove_all(root);
}

TEST_F(AssetManagerTests, MemoryUsageBindings)
{
    auto [resident, pending] = AssetManager::Get().GetMemoryUsage();
    EXPECT_EQ(resident, 0u);
    EXPECT_EQ(pending, 0u);
    AssetManager::MemoryUsage usage{.Resident = 7, .Pending = 3, .Decoded = 5};
    const auto& [live, waiting] = usage;
    EXPECT_EQ(&live, &usage.Resident);
    EXPECT_EQ(&waiting, &usage.Pending);
    EXPECT_EQ(usage.Decoded, 5u);
}

TEST_F(AssetManagerTests, MockSpatialProvider)
{
    auto& assets = AssetManager::Get();
    const UUID id;
    EXPECT_EQ(assets.RequestAsset(id).Status(), ResidencyStatus::Pending);
    EXPECT_FALSE(assets.GetStreamingCapabilities().MipRanges);
    EXPECT_EQ(assets.RequestMipRange(id, 0, 0).Status(), ResidencyStatus::Invalid);
    EXPECT_EQ(assets.RequestMeshLOD(id, 2).Status(), ResidencyStatus::Unsupported);
    EXPECT_EQ(assets.RequestMipRange(id, 1, 3).Status(), ResidencyStatus::Unsupported);
    auto ticket = assets.RequestMeshLOD(id, 2, 1, FallbackPolicy::Whole);
    EXPECT_EQ(ticket.Effective(), ResidencyDetail{});
    auto subscription = assets.RegisterDemandProvider([id] {
        return std::vector<Demand>{{id, {DetailKind::Mips, 1, 3}, 7, FallbackPolicy::Whole}};
    });
    assets.PublishPending();
    const auto state = assets.QueryResidency(id);
    EXPECT_EQ(state.DemandCount, 2u);
    EXPECT_EQ(state.Priority, 7);
    EXPECT_EQ(state.Effective, ResidencyDetail{});
    EXPECT_EQ(ticket.Status(), ResidencyStatus::Failed);
}

TEST_F(AssetManagerTests, Detach)
{
    auto& assets = AssetManager::Get();
    int calls = 0;
    auto subscription = assets.RegisterDemandProvider([&] {
        ++calls;
        return std::vector<Demand>{};
    });
    subscription.reset();
    assets.PublishPending();
    EXPECT_EQ(calls, 0);
}

TEST_F(AssetManagerTests, MissingCatalog)
{
    struct UnexpectedResolver final : IAssetFileResolver
    {
        std::optional<std::filesystem::path> Resolve(AssetType, const std::filesystem::path&) const override
        {
            ADD_FAILURE();
            return {};
        }
    };
    auto& assets = AssetManager::Get();
    assets.SetAssetFileResolver(CreateRef<UnexpectedResolver>());
    auto ticket = assets.RequestAsset(UUID());
    assets.PublishPending();
    EXPECT_EQ(ticket.Status(), ResidencyStatus::Failed);
    EXPECT_EQ(assets.GetMetadataFileAccessCount(), 0u);
}

TEST(AssetExecutorTests, Pressure)
{
    AssetManager assets;
    assets.Init();
    const UUID id;
    const auto root = std::filesystem::temp_directory_path() / std::to_string(uint64_t(id));
    std::filesystem::create_directories(root / "Shader");
    const auto file = root / "Shader/a.spv";
    std::ofstream(file) << "data";
    ASSERT_TRUE(AssetSerializer::WriteMetadata({id, AssetType::Shader, file}));
    assets.SetAssetRoot(root);
    ASSERT_TRUE(AssetRegistry::Get().Contains(id));
    assets.SetReadLimits(3, 1024);
    auto ticket = assets.RequestAsset(id);
    assets.WaitForIdle();
    EXPECT_EQ(ticket.Status(), ResidencyStatus::Failed);
    EXPECT_EQ(assets.GetMemoryUsage().Compressed, 0u);
    EXPECT_EQ(assets.GetMemoryUsage().Pending, 0u);
    assets.SetReadLimits(4, 1024);
    auto retry = assets.RequestAsset(id);
    assets.WaitForIdle();
    EXPECT_EQ(retry.Status(), ResidencyStatus::Published);
    assets.Shutdown();
    std::filesystem::remove_all(root);
}

TEST(AssetExecutorTests, TemporaryBudgetPressureKeepsDemandPending)
{
    for (int limit = 0; limit < 3; ++limit)
    {
        SCOPED_TRACE(limit);
        const UUID first, second;
        const auto root = std::filesystem::temp_directory_path() / std::to_string(uint64_t(first));
        std::filesystem::create_directories(root / "Mesh");
        auto executor = IAssetExecutor::Create();
        auto* io = executor.get();
        AssetManager assets;
        assets.Init(std::move(executor));
        for (auto id : {first, second})
        {
            const auto name = std::to_string(uint64_t(id));
            std::ofstream(root / "Mesh" / name, std::ios::binary) << Triangle;
            ASSERT_TRUE(AssetRegistry::Get().RegisterAsset({id, AssetType::Mesh, name}));
        }
        assets.SetAssetRoot(root);
        assets.SetReadLimits(limit == 0 ? Triangle.size() : 65536, limit == 1 ? 16384 : 65536);
        assets.SetMemoryLimits(65536, limit == 2 ? 1500 : 65536);
        TaskSystem::Init(1);
        std::promise<void> release;
        auto blocker = TaskSystem::SubmitFuture([&] { release.get_future().wait(); });
        auto a = assets.RequestAsset(first);
        assets.PublishPending();
        io->WaitForIdle();
        auto b = assets.RequestAsset(second);
        assets.PublishPending();
        io->WaitForIdle();
        EXPECT_TRUE(assets.QueryResidency(second).Pending);
        release.set_value();
        assets.WaitForIdle();
        TaskSystem::Shutdown();
        EXPECT_EQ(a.Status(), ResidencyStatus::Published);
        EXPECT_EQ(b.Status(), ResidencyStatus::Published);
        assets.Shutdown();
        std::filesystem::remove_all(root);
    }
}

TEST(AssetExecutorTests, CancelRead)
{
    const UUID id;
    const auto root = std::filesystem::temp_directory_path() / std::to_string(uint64_t(id));
    std::filesystem::create_directories(root / "Mesh");
    std::ofstream(root / "Mesh/triangle", std::ios::binary) << Triangle;
    auto executor = IAssetExecutor::Create();
    auto* io = executor.get();
    AssetManager assets;
    assets.Init(std::move(executor));
    assets.SetAssetRoot(root);
    ASSERT_TRUE(AssetRegistry::Get().RegisterAsset({id, AssetType::Mesh, "triangle"}));
    TaskSystem::Init(1);
    std::promise<void> release;
    auto blocker = TaskSystem::SubmitFuture([&] { release.get_future().wait(); });
    auto ticket = assets.RequestAsset(id);
    assets.PublishPending();
    io->WaitForIdle();
    EXPECT_EQ(assets.GetMemoryUsage().Compressed, Triangle.size());
    EXPECT_GT(assets.GetMemoryUsage().Scratch, 0u);
    EXPECT_GT(assets.GetMemoryUsage().Decoded, 0u);
    EXPECT_THROW(assets.SetReadLimits(3, 1024), std::invalid_argument);
    EXPECT_THROW(assets.SetMemoryLimits(1024, 1), std::invalid_argument);
    assets.CancelRequest(ticket);
    assets.PublishPending();
    EXPECT_EQ(ticket.Status(), ResidencyStatus::Cancelled);
    EXPECT_FALSE(assets.QueryResidency(id).Pending);
    auto shared = assets.RequestAsset(id);
    assets.PublishPending();
    EXPECT_EQ(assets.GetAsset(AssetType::Mesh, "triangle").ID, id);
    assets.CancelRequest(shared);
    assets.PublishPending();
    EXPECT_TRUE(assets.QueryResidency(id).Pending);
    release.set_value();
    assets.WaitForIdle();
    TaskSystem::Shutdown();
    EXPECT_EQ(assets.GetMemoryUsage().Compressed, 0u);
    EXPECT_EQ(assets.GetMemoryUsage().Scratch, 0u);
    EXPECT_EQ(assets.GetMemoryUsage().Decoded, 0u);
    EXPECT_EQ(assets.GetMemoryUsage().Pending, 0u);
    EXPECT_TRUE(assets.IsAssetLoaded(id));
    assets.Shutdown();
    std::filesystem::remove_all(root);
}

TEST_F(AssetManagerTests, RootChangeRequiresRestart)
{
    auto& assets = AssetManager::Get();
    const UUID first, second;
    const auto base = std::filesystem::temp_directory_path() / std::to_string(uint64_t(first));
    const auto makeRoot = [&](const char* name, UUID id)
    {
        const auto root = base / name;
        std::filesystem::create_directories(root / "Shader");
        const auto file = root / "Shader/same.spv";
        std::ofstream(file, std::ios::binary) << name;
        EXPECT_TRUE(AssetSerializer::WriteMetadata({id, AssetType::Shader, file}));
        return root;
    };
    const auto a = makeRoot("a", first);
    const auto b = makeRoot("bb", second);
    const auto verify = [&](UUID id, size_t size)
    {
        auto ticket = assets.RequestAsset(id);
        assets.WaitForIdle();
        EXPECT_EQ(ticket.Status(), ResidencyStatus::Published);
        const auto handle = assets.GetAsset(AssetType::Shader, "same.spv");
        EXPECT_EQ(handle.ID, id);
        const auto shader = assets.GetResource<ShaderAsset>(handle);
        ASSERT_TRUE(shader);
        EXPECT_EQ(shader->GetBufferSize(), size);
    };

    assets.SetAssetRoot(a);
    EXPECT_NO_THROW(assets.SetAssetRoot(a));
    EXPECT_THROW(assets.SetAssetRoot(b), std::logic_error);
    EXPECT_THROW(assets.SetAssetFileResolver(IAssetFileResolver::Create(b)), std::logic_error);
    verify(first, 1);
    assets.Shutdown();
    assets.Init();
    assets.SetAssetRoot(b);
    EXPECT_FALSE(AssetRegistry::Get().Contains(first));
    EXPECT_FALSE(assets.IsAssetLoaded(first));
    verify(second, 2);
    assets.Shutdown();
    std::filesystem::remove_all(base);
}

TEST(UploadTests, BusyFrame)
{
    bool busy = true;
    RHI::CompletionFrontier frontier;
    UploadScheduler scheduler;
    scheduler.SetBackend([&] { return !busy; }, [] { return RHI::QueueToken{1, 7}; },
                         [&](const auto& uses) { return frontier.IsComplete(uses); });
    int prepared = 0;
    auto prepare = [&] { ++prepared; return [] {}; };
    auto first = scheduler.Enqueue(16, prepare);
    auto second = scheduler.Enqueue(16, prepare);
    EXPECT_EQ(scheduler.Pump({}).Deferred, 2u);
    EXPECT_EQ(prepared, 0);
    busy = false;
    UploadBudget budget;
    budget.Outstanding = 32;
    EXPECT_EQ(scheduler.Pump(budget).Submissions, 1u);
    EXPECT_EQ(prepared, 2);
    EXPECT_FALSE(first->Ready);
    auto third = scheduler.Enqueue(16, prepare);
    frontier.Signal({0, 99});
    EXPECT_EQ(scheduler.Pump(budget).Deferred, 1u);
    EXPECT_FALSE(second->Ready);
    frontier.Signal({1, 7});
    EXPECT_EQ(scheduler.Pump(budget).Deferred, 0u);
    EXPECT_TRUE(first->Ready && second->Ready);
    EXPECT_EQ(prepared, 3);
}

TEST(UploadTests, BusyOnlyChargesPreparedJobs)
{
    for (size_t prefix : {0u, 8u})
    {
        UploadScheduler scheduler;
        uint64_t submissions = 0;
        scheduler.SetBackend([] { return true; }, [&] { return RHI::QueueToken{0, ++submissions}; },
                             [](const auto&) { return false; });
        auto prepare = [] { return [] {}; };
        auto first = prefix ? scheduler.Enqueue(prefix, prepare) : nullptr;
        unsigned attempts = 0;
        auto retry = scheduler.Enqueue(UploadBudget::Ring + 1, [&]
        {
            if (!attempts++)
                throw RHI::UploadBusy();
            return prepare();
        });
        UploadBudget budget;
        budget.Dedicated = UploadBudget::Ring + 1;
        budget.Outstanding = budget.Dedicated + prefix;
        auto report = scheduler.Pump(budget);
        EXPECT_EQ(report.Bytes, prefix);
        EXPECT_EQ(report.Outstanding, prefix);
        EXPECT_EQ(report.Deferred, 1u);
        EXPECT_EQ(submissions, prefix ? 1u : 0u);
        EXPECT_FALSE(retry->Ready);
        EXPECT_EQ(scheduler.Pump(budget).Deferred, 0u);
        EXPECT_EQ(attempts, 2u);
    }
}

TEST(TextureSerializerTests, ReportsInvalidInputWithPath)
{
    std::ostringstream output;
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(output);
    auto& logs = Opal::LogRegistry::Get();
    logs.AddObserver(sink);
    TextureSerializer serializer;
    EXPECT_FALSE(serializer.Load({}, {.FilePath = "empty.png"}));
    EXPECT_FALSE(serializer.Load({'b', 'a', 'd'}, {.FilePath = "corrupt.png"}));
    logs.RemoveObserver(sink);
    EXPECT_NE(output.str().find("empty.png"), std::string::npos);
    EXPECT_NE(output.str().find("corrupt.png"), std::string::npos);
}

TEST(UploadTests, BusyAfterPartialPreparationRetainsOnlyRecordedBytes)
{
    UploadScheduler scheduler;
    scheduler.SetBackend([] { return true; }, [] { return RHI::QueueToken{0, 1}; },
                         [](const auto&) { return false; });
    auto retry = scheduler.Enqueue(12, []() -> UploadScheduler::Commit { throw RHI::UploadBusy(8); });
    const auto report = scheduler.Pump({});
    EXPECT_EQ(report.Bytes, 8u);
    EXPECT_EQ(report.Outstanding, 8u);
    EXPECT_EQ(report.Submissions, 1u);
    EXPECT_EQ(report.Deferred, 1u);
    EXPECT_FALSE(retry->Ready);
}

TEST(UploadTests, Oversized)
{
    UploadScheduler scheduler;
    UploadBudget budget;
    budget.Dedicated = 64;
    auto result = scheduler.Enqueue(UploadBudget::Ring + 1, [] { ADD_FAILURE(); return [] {}; });
    EXPECT_EQ(scheduler.Pump(budget).Rejected, 1u);
    EXPECT_TRUE(result->Ready);
    EXPECT_FALSE(result->CommitReady);
}

TEST(UploadTests, PressureAndCancellation)
{
    UploadScheduler scheduler;
    RHI::CompletionFrontier frontier;
    uint64_t submitted = 0;
    scheduler.SetBackend([] { return true; }, [&] { return RHI::QueueToken{0, ++submitted}; },
                         [&](const auto& uses) { return frontier.IsComplete(uses); });
    auto cancelled = scheduler.Enqueue(1, [] { ADD_FAILURE(); return [] {}; });
    cancelled.reset();
    int attempts = 0;
    auto pin = std::make_shared<int>(0);
    std::weak_ptr<int> lifetime = pin;
    auto result = scheduler.Enqueue(1, [&, pin]
    {
        if (!attempts++)
            throw RHI::UploadBusy();
        return [pin] { ++*pin; };
    });
    pin.reset();
    UploadBudget budget;
    budget.Submissions = 0;
    EXPECT_EQ(scheduler.Pump(budget).Deferred, 1u);
    budget.Submissions = 1;
    budget.Preparation = std::chrono::microseconds::zero();
    EXPECT_EQ(scheduler.Pump(budget).Deferred, 1u);
    EXPECT_EQ(attempts, 0);
    EXPECT_EQ(scheduler.Pump({}).Deferred, 1u);
    EXPECT_EQ(scheduler.Pump({}).Deferred, 0u);
    EXPECT_EQ(attempts, 2);
    result.reset();
    EXPECT_FALSE(lifetime.expired());
    frontier.Signal({0, submitted});
    EXPECT_EQ(scheduler.Pump({}).Outstanding, 0u);
    EXPECT_TRUE(lifetime.expired());
}

namespace
{
    struct PublicationTests : AssetManagerTests
    {
        AssetManager& Assets = AssetManager::Get();
        std::filesystem::path Root = std::filesystem::temp_directory_path() / std::to_string(uint64_t(UUID()));
        IAssetExecutor* Reader = nullptr;

        void SetUp() override
        {
            auto executor = IAssetExecutor::Create();
            Reader = executor.get();
            Assets.Init(std::move(executor));
            Assets.SetMemoryLimits(1024 * 1024, 64 * 1024 * 1024);
            std::filesystem::create_directories(Root / "Mesh");
            for (uint64_t id : {71, 72, 73})
            {
                const auto path = Root / "Mesh" / std::to_string(id);
                std::ofstream(path) << Triangle;
                ASSERT_TRUE(AssetSerializer::WriteMetadata({id, AssetType::Mesh, path}));
            }
            Assets.SetGraphicsAPI(RHI::GraphicsAPI::Vulkan);
            WriteSurfaceShader(Root);
            Assets.SetAssetRoot(Root);
        }

        void TearDown() override
        {
            Assets.Shutdown();
            Assets.SetMemoryLimits(512 * 1024 * 1024, 512 * 1024 * 1024);
            std::filesystem::remove_all(Root);
        }

        void Decode()
        {
            Assets.PublishPending(0);
            Reader->WaitForIdle();
            Reader->WaitForDecodes();
        }
    };
}

TEST_F(PublicationTests, StaleUpload)
{
    RHI::CompletionFrontier frontier;
    uint32_t queue = 0;
    Assets.SetUploadBackend([&] { return RHI::QueueToken{queue++, 1}; },
                            [&](const auto& uses) { return frontier.IsComplete(uses); });
    int commits = 0;
    Assets.SetUploader(AssetType::Mesh, [&](const Ref<IAsset>& asset)
    {
        return [&, asset] { ++commits; };
    });
    auto a = Assets.RequestAsset(71);
    Decode();
    Assets.PublishPending();
    ASSERT_EQ(queue, 1u);
    Assets.CancelRequest(a);
    Assets.PublishPending();
    EXPECT_GT(Assets.GetMemoryUsage().Retiring, 0u);
    auto b = Assets.RequestAsset(71);
    Decode();
    Assets.PublishPending();
    ASSERT_EQ(queue, 2u);
    frontier.Signal({1, 1});
    Assets.PublishPending();
    const auto newer = Assets.PinResident(71);
    ASSERT_TRUE(newer.Asset);
    frontier.Signal({0, 1});
    Assets.PublishPending();
    EXPECT_EQ(Assets.PinResident(71).Asset, newer.Asset);
    EXPECT_EQ(Assets.GetMemoryUsage().Retiring, 0u);
    EXPECT_EQ(commits, 1);
}

TEST_F(PublicationTests, PinnedEviction)
{
    auto ticket = Assets.RequestAsset(71);
    Assets.WaitForIdle();
    auto prior = Assets.PinResident(71);
    ASSERT_TRUE(prior.Asset);
    const auto bytes = prior.Asset->GetMemoryUsage();
    ASSERT_TRUE(Assets.ReloadAsset(71));
    Assets.WaitForIdle();
    EXPECT_EQ(Assets.GetMemoryUsage().Retiring, bytes);
    EXPECT_NE(Assets.PinResident(71).Revision, prior.Revision);
    EXPECT_EQ(Assets.PinResident(71).Generation, prior.Generation);
    Assets.CancelRequest(ticket);
    Assets.SetCacheSize(bytes);
    auto next = Assets.RequestAsset(72);
    Decode();
    EXPECT_TRUE(Assets.PublishReady({}).Pressure);
    EXPECT_FALSE(Assets.PinResident(72).Asset);
    prior = {};
    Assets.WaitForIdle();
    EXPECT_EQ(next.Status(), ResidencyStatus::Published);
    EXPECT_EQ(Assets.GetMemoryUsage().Retiring, 0u);
}

TEST_F(PublicationTests, FailedReload)
{
    int gpuVersion = 0;
    Assets.SetUploader(AssetType::Mesh, [&](const auto&) -> AssetManager::CommitUpload
    {
        if (gpuVersion)
            return {};
        return [&] { ++gpuVersion; };
    });
    auto ticket = Assets.RequestAsset(71);
    Assets.WaitForIdle();
    const auto before = Assets.PinResident(71);
    ASSERT_TRUE(before.Asset);
    ASSERT_TRUE(Assets.ReloadAsset(71));
    Assets.WaitForIdle();
    const auto after = Assets.PinResident(71);
    ASSERT_EQ(after.Asset, before.Asset);
    EXPECT_EQ(after.Asset->GetID(), UUID(71));
    EXPECT_EQ(after.Asset->GetMagic(), before.Asset->GetMagic());
    EXPECT_EQ(after.Revision, before.Revision);
    EXPECT_EQ(gpuVersion, 1);
}

TEST_F(PublicationTests, AgePendingDemand)
{
    auto first = Assets.RequestAsset(71, 5);
    Assets.WaitForIdle();
    auto pin = Assets.PinResident(71);
    ASSERT_TRUE(pin.Asset);
    Assets.SetCacheSize(pin.Asset->GetMemoryUsage());
    auto peer = Assets.RequestAsset(72, 5);
    Decode();
    for (int boundary = 0; boundary < 120; ++boundary)
        Assets.PublishPending();
    EXPECT_TRUE(Assets.IsAssetLoaded(71));
    EXPECT_FALSE(Assets.IsAssetLoaded(72));
    pin = {};
    Assets.PublishPending();
    EXPECT_TRUE(Assets.IsAssetLoaded(72));
    EXPECT_FALSE(Assets.IsAssetLoaded(71));
    EXPECT_EQ(peer.Status(), ResidencyStatus::Published);
}

TEST_F(PublicationTests, NotificationBudget)
{
    int calls = 0;
    const auto callback = Assets.AddReloadCallback([&](AssetType, UUID id)
    {
        EXPECT_TRUE(Assets.PinResident(id).Asset);
        ++calls;
    });
    auto request = Assets.RequestAsset(71);
    Decode();
    PublicationBudget budget;
    budget.Notifications = std::chrono::microseconds::zero();
    budget.Preparation = std::chrono::microseconds::zero();
    EXPECT_EQ(Assets.PublishReady(budget).Published, 0u);
    budget.Preparation = std::chrono::seconds(1);
    EXPECT_EQ(Assets.PublishReady(budget).Published, 1u);
    EXPECT_EQ(calls, 0);
    budget.Notifications = std::chrono::seconds(1);
    EXPECT_EQ(Assets.PublishReady(budget).Notified, 1u);
    EXPECT_EQ(calls, 1);
    Assets.RemoveReloadCallback(callback);
}

TEST_F(PublicationTests, Shutdown)
{
    const auto handle = Assets.AddReloadCallback([](auto, auto) { ADD_FAILURE(); });
    auto request = Assets.RequestAsset(71);
    Assets.WaitForIdle();
    EXPECT_TRUE(Assets.RemoveReloadCallback(handle));
    Assets.Shutdown();
    Assets.DispatchReloadCallbacks();
}

TEST_F(PublicationTests, CameraReversalDuringShaderReload)
{
    uint64_t visible = 71;
    auto camera = Assets.RegisterDemandProvider([&] { return std::vector<Demand>{{visible, {}, 9}}; });
    auto shader = Assets.RequestAsset(101);
    const auto start = std::chrono::steady_clock::now();
    Assets.WaitForIdle();
    ASSERT_TRUE(Assets.PinResident(visible).Asset);
    RecordProperty("FirstResidentUs", std::to_string(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - start).count()));
    auto before = Assets.PinResident(101);
    ASSERT_TRUE(before.Asset);
    const size_t capacity = Assets.GetMemoryUsage().Resident + before.Asset->GetMemoryUsage();
    RecordProperty("CapacityBytes", std::to_string(capacity));
    Assets.SetCacheSize(capacity);
    size_t callbacks = 0;
    auto subscription = Assets.AddReloadCallback([&](auto, UUID id)
    {
        EXPECT_TRUE(Assets.PinResident(id).Asset);
        ++callbacks;
    });
    ASSERT_TRUE(Assets.ReloadAsset(101));
    for (auto id : {72, 73, 72, 71})
    {
        visible = id;
        Decode();
        for (int frame = 0; frame < 5; ++frame)
        {
            Assets.PublishReady({});
            EXPECT_LE(Assets.GetMemoryUsage().Committed(), capacity);
        }
        ASSERT_TRUE(Assets.PinResident(id).Asset);
    }
    EXPECT_NE(Assets.PinResident(101).Revision, before.Revision);
    EXPECT_EQ(Assets.PinResident(101).Generation, before.Generation);
    EXPECT_EQ(Assets.PinResident(101).Asset->GetMagic(), before.Asset->GetMagic());
    EXPECT_EQ(callbacks, 5u);
    Assets.RemoveReloadCallback(subscription);
}

TEST_F(PublicationTests, ReadyWorkBehindBlockedUploads)
{
    RHI::CompletionFrontier frontier;
    uint64_t submitted = 0;
    Assets.SetUploadBackend([&] { return RHI::QueueToken{0, ++submitted}; },
                            [&](const auto& uses) { return frontier.IsComplete(uses); });
    Assets.SetUploader(AssetType::Mesh, [](const auto&) { return [] {}; });
    auto a = Assets.RequestAsset(71);
    auto b = Assets.RequestAsset(72);
    Decode();
    auto shader = Assets.RequestAsset(101);
    Decode();
    PublicationBudget budget{.Candidates = 1, .Preparation = std::chrono::seconds(1)};
    for (int i = 0; i < 4; ++i)
        EXPECT_LE(Assets.PublishReady(budget).AdmissionScans, budget.Candidates);
    EXPECT_EQ(submitted, 2u);
    EXPECT_EQ(shader.Status(), ResidencyStatus::Published);
    EXPECT_EQ(a.Status(), ResidencyStatus::Pending);
    EXPECT_EQ(b.Status(), ResidencyStatus::Pending);
    frontier.Signal({0, submitted});
    Assets.WaitForIdle();
}
