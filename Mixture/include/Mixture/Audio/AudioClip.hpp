#pragma once
#include "Mixture/Assets/AssetSerializer.hpp"
#include <span>
#include <vector>

namespace Mixture
{
	inline constexpr size_t ClipLimit = 2 * 1024 * 1024;

	/** Immutable interleaved stereo samples at 48 kHz. */
	class AudioClip final : public IAsset
	{
	public:
		AudioClip(UUID id, std::string name, std::vector<float> samples) : Samples(std::move(samples)), m_ID(id), m_Name(std::move(name)) {}

		const std::vector<float> Samples;

		UUID GetID() const override
		{
			return m_ID;
		}

		AssetType GetType() const override
		{
			return AssetType::AudioClip;
		}

		const std::string& GetName() const override
		{
			return m_Name;
		}

		size_t GetMemoryUsage() const override
		{
			return sizeof(*this) + Samples.capacity() * sizeof(float) + m_Name.capacity();
		}

	private:
		UUID m_ID;
		std::string m_Name;
	};

	auto DecodeWav(std::span<const std::byte> data, const AssetMetadata& metadata = {}) -> std::expected<Ref<AudioClip>, std::string>;

	class AudioSerializer final : public AssetSerializer
	{
	public:
		Ref<IAsset> Load(const Vector<char>& data, const AssetMetadata& metadata) override;
	};
} // namespace Mixture
