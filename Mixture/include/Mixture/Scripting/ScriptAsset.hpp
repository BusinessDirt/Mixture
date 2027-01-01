#pragma once
#include "Mixture/Assets/AssetSerializer.hpp"

namespace Mixture
{
	inline constexpr size_t ScriptLimit = 65536;

	class ScriptAsset final : public IAsset
	{
	public:
		ScriptAsset(const AssetMetadata& meta, std::string source) : Source(std::move(source)), m_ID(meta.ID), m_Name(meta.FilePath.filename().string()) {}

		const std::string Source;

		UUID GetID() const override
		{
			return m_ID;
		}

		AssetType GetType() const override
		{
			return AssetType::Script;
		}

		const std::string& GetName() const override
		{
			return m_Name;
		}

		size_t GetMemoryUsage() const override
		{
			return sizeof(*this) + Source.capacity() + m_Name.capacity();
		}

	private:
		UUID m_ID;
		std::string m_Name;
	};

	/** Loading never invokes Lua. Source can be inspected and repaired before trust. */
	class ScriptSerializer final : public AssetSerializer
	{
	public:
		Ref<IAsset> Load(const Vector<char>& data, const AssetMetadata& metadata) override;
	};
} // namespace Mixture
