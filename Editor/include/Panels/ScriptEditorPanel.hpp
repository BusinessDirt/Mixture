#pragma once
#include "Panels/IEditorPanel.hpp"
#include "Mixture/Scripting/ScriptAsset.hpp"
#include <vector>

namespace Mixture
{
	class ScriptEditorPanel final : public IEditorPanel
	{
	public:
		ScriptEditorPanel() : IEditorPanel("Script Editor", false) {}

		void OnDrawImGui() override;

	private:
		void Open(UUID id);
		void Save();
		UUID m_ID = 0;
		std::vector<char> m_Buffer;
		std::string m_Saved, m_Message;
	};
} // namespace Mixture
