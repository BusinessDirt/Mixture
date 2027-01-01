#pragma once
#include "Panels/IEditorPanel.hpp"
#include "Mixture/Scripting/ScriptAsset.hpp"
#include <vector>
#include <expected>
#include <future>

namespace Mixture
{
	class ScriptEditorPanel final : public IEditorPanel
	{
	public:
		ScriptEditorPanel() : IEditorPanel("Script Editor", false) {}

		void OnDrawImGui() override;
		void OnUpdate(float dt) override;
		void OnDetach() override;

	private:
		void Open(UUID id);
		void Save();
		UUID m_ID = 0;
		std::vector<char> m_Buffer;
		std::string m_Saved, m_Message;
		std::future<std::expected<void, std::string>> m_Check;
		bool m_SaveAfterCheck = false;
		bool m_Superseded = false;
	};
} // namespace Mixture
