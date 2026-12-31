#pragma once

#include "RuntimeFixtures.hpp"
#include "Mixture/Assets/AssetManager.hpp"
#include "Mixture/Assets/RuntimeAssets.hpp"
#include "Mixture/Assets/Textures/TextureAsset.hpp"

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>

namespace Mixture::Tests
{
    inline void UploadFixtures(RHI::IGraphicsContext& context, Ref<RHI::ITexture>& image)
    {
        auto root = std::filesystem::temp_directory_path() / std::to_string(uint64_t(UUID()));
        std::filesystem::create_directories(root / "Texture");
        std::filesystem::create_directories(root / "Mesh");
        std::ofstream(root / "Texture/a.ppm", std::ios::binary) << "P6\n1 1\n255\nabc";
        std::ofstream(root / "Mesh/triangle") << RuntimeFixtures::Triangle;
        AssetManager manager;
        manager.Init();
        manager.ConfigureUploads(context);
        manager.SetAssetRoot(root);
        auto surface = manager.GetAsset(AssetType::Texture, "a.ppm");
        auto triangle = manager.GetAsset(AssetType::Mesh, "triangle");
        manager.WaitForIdle();
        auto texture = std::dynamic_pointer_cast<const TextureAsset>(manager.QueryResidency(surface.ID).Pin);
        auto mesh = std::dynamic_pointer_cast<const MeshAsset>(manager.QueryResidency(triangle.ID).Pin);
        ASSERT_TRUE(texture && texture->Texture);
        ASSERT_TRUE(mesh && mesh->VertexBuffer && mesh->IndexBuffer);
        EXPECT_EQ(mesh->VertexBuffer->GetSize(), sizeof(mesh->Vertices));
        EXPECT_EQ(mesh->IndexBuffer->GetSize(), sizeof(mesh->Indices));
        image = texture->Texture;
        const auto bytes = texture->GetMemoryUsage() + mesh->GetMemoryUsage() + texture->GetDataSize() +
            sizeof(mesh->Vertices) + sizeof(mesh->Indices);
        EXPECT_EQ(manager.GetMemoryUsage().Committed(), bytes);
        manager.SetUploader(AssetType::Texture, [](const auto&) { return AssetManager::CommitUpload{}; });
        ASSERT_TRUE(manager.ReloadAsset(surface.ID));
        manager.WaitForIdle();
        EXPECT_EQ(manager.PinResident(surface.ID).Asset, texture);
        EXPECT_EQ(texture->Texture, image);
        manager.SetCacheSize(0);
        EXPECT_EQ(manager.GetMemoryUsage().Retiring, bytes);
        const auto pixels = texture->GetDataSize();
        texture.reset();
        EXPECT_EQ(manager.GetMemoryUsage().Retiring, pixels + mesh->GetMemoryUsage() +
            sizeof(mesh->Vertices) + sizeof(mesh->Indices));
        manager.Shutdown();
        std::filesystem::remove_all(root);
        if (context.GetAPI() == RHI::GraphicsAPI::Vulkan)
        {
            ASSERT_TRUE(image->History()->Writer.Value);
            // Preparation can cross the time budget between assets. Both mesh
            // buffers belong to one indivisible preparation, even on a slow GPU.
            const auto vertex = mesh->VertexBuffer->History()->Writer;
            const auto index = mesh->IndexBuffer->History()->Writer;
            ASSERT_TRUE(vertex.Value);
            EXPECT_EQ(vertex.Value, index.Value);
            EXPECT_EQ(vertex.Queue, index.Queue);
            ASSERT_TRUE(image->History()->Last);
            EXPECT_EQ(image->History()->Last->Owner, image->History()->Writer.Queue);
            EXPECT_EQ(image->History()->Last->Layout, RHI::ResourceState::ShaderResource);
        }
    }
}
