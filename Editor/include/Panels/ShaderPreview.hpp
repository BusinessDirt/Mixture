#pragma once
#include "Mixture/Assets/Shaders/SlangShaderReflector.hpp"
#include "Mixture/Assets/Shaders/ShaderCompiler.hpp"
#include "Mixture/Util/UUID.hpp"
#include <chrono>
#include <charconv>
#include <optional>
#include <string>
#include <utility>

namespace Mixture
{
	/** UI-thread debounce and publication. Workers receive an owned source copy. */
	class ShaderPreview
	{
	public:
		using Clock = std::chrono::steady_clock;

		struct Request
		{
			UUID ID;
			uint64_t Revision;
			std::string Source;
		};

		void QueuePreview(UUID shader, std::string source, uint64_t revision, Clock::time_point now = Clock::now())
		{
			if (revision <= m_Revision)
				return;
			m_Revision = revision;
			if (shader != m_ID)
				m_LastGood.reset();
			m_ID = shader;
			m_Pending = Request{shader, revision, std::move(source)};
			m_Due = now + std::chrono::milliseconds(250);
			m_Diagnostics.clear();
			m_Line = 0;
		}

		std::optional<Request> Take(Clock::time_point now = Clock::now())
		{
			if (now < m_Due)
				return {};
			return std::exchange(m_Pending, std::nullopt);
		}

		bool ApplyPreview(uint64_t revision, ShaderCompileResult result)
		{
			if (revision != m_Revision || m_Pending)
				return false;
			m_Diagnostics = std::move(result.Diagnostics);
			if (result.Succeeded())
			{
				m_LastGood = std::move(result.Reflection);
				m_Valid = revision;
			}
			else if (m_Diagnostics.empty())
				m_Diagnostics = "Shader compilation failed";
			const auto file = m_Diagnostics.find(".slang");
			if (file != std::string::npos)
			{
				auto start = m_Diagnostics.find_first_of("(:", file + 6);
				if (start != std::string::npos)
				{
					const char* begin = m_Diagnostics.data() + start + 1;
					std::from_chars(begin, m_Diagnostics.data() + m_Diagnostics.size(), m_Line);
				}
			}
			return true;
		}

		bool Valid() const
		{
			return m_Valid && m_Valid == m_Revision;
		}

		const auto& Reflection() const
		{
			return m_LastGood;
		}

		const auto& Diagnostics() const
		{
			return m_Diagnostics;
		}

		size_t Line() const
		{
			return m_Line;
		}

	private:
		UUID m_ID = 0;
		uint64_t m_Revision = 0, m_Valid = 0;
		size_t m_Line = 0;
		Clock::time_point m_Due{};
		std::optional<Request> m_Pending;
		std::optional<ShaderReflectionData> m_LastGood;
		std::string m_Diagnostics;
	};
} // namespace Mixture
