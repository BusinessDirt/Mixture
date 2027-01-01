#pragma once

#include "Panels/IEditorPanel.hpp"
#include "EditorContext.hpp"
#include "AssetBrowserModel.hpp"
#include "ThumbnailCache.hpp"
#include "Mixture/Assets/ResidencyManager.hpp"
#include <unordered_map>
#include <map>
#include "Mixture/Assets/IAsset.hpp"
#include <array>
#include <expected>
#include <filesystem>
#include <future>
#include <string>

namespace Mixture
{
	/**
	 * @brief Panel responsible for browsing project asset files and directories.
	 */
	class ContentBrowserPanel final : public IEditorPanel
	{
	public:
		explicit ContentBrowserPanel(std::filesystem::path assetsPath = "Assets", Ref<EditorContext> context = {});
		void OnUpdate(float dt) override;
		void OnDetach() override;
		~ContentBrowserPanel() override = default;

		void OnDrawImGui() override;

		/** Sets the root assets path for the browser. */
		void SetBaseDirectory(std::filesystem::path baseDirectory)
		{
			OnDetach();
			m_BaseDirectory = std::move(baseDirectory);
			m_CurrentDirectory.clear();
		}

	private:
		void Refresh(float dt);
		void MoveSelection(bool trash);
		AssetMetadata m_Target;
		std::array<char, 512> m_Destination{};
		ThumbnailCache m_Previews;
		std::unordered_map<UUID, ResidencyManager::Ticket> m_VisibleTextures;
		AssetBrowserModel m_Model;
		std::future<AssetBrowserModel::Changes> m_Scan;
		std::map<std::filesystem::path, AssetBrowserModel::Row> m_Rows;
		std::array<char, 128> m_Filter{};
		AssetType m_Type = AssetType::None;
		float m_UntilScan = 0;
		std::string m_ScanError;
		Ref<EditorContext> m_Context;
		std::array<char, 1024> m_Source{};
		std::future<std::expected<AssetMetadata, std::string>> m_Import;
		std::string m_ImportMessage;
		std::filesystem::path m_BaseDirectory;
		std::filesystem::path m_CurrentDirectory;
		float m_Padding = 16.0f;
		float m_ThumbnailSize = 96.0f;
	};
} // namespace Mixture
