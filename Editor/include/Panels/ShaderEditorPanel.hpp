#pragma once
#include "Panels/IEditorPanel.hpp"
#include "Panels/ShaderPreview.hpp"
#include <future>
#include <vector>

namespace Mixture
{
	class ShaderEditorPanel final : public IEditorPanel
	{
	public:
		ShaderEditorPanel() : IEditorPanel("Shader Editor", false) {}

		void OnUpdate(float) override;
		void OnDrawImGui() override;
		void OnDetach() override;

	private:
		void Open(UUID id);
		void Save();
		void Queue();
		ShaderPreview m_Model;
		std::future<ShaderCompileResult> m_Job;
		uint64_t m_Revision = 0, m_Running = 0;
		UUID m_ID = 0;
		std::vector<char> m_Buffer;
		std::string m_Saved, m_Message;
		bool m_Jump = false;
	};
} // namespace Mixture
