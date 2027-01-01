#include "mxpch.hpp"
#include "Mixture/Audio/AudioClip.hpp"
#include <bit>
#include <cstring>

namespace Mixture
{
	auto DecodeWav(std::span<const std::byte> data, const AssetMetadata& metadata) -> std::expected<Ref<AudioClip>, std::string>
	{
		auto word = [data](size_t p)
		{ return std::to_integer<uint16_t>(data[p]) | (std::to_integer<uint16_t>(data[p + 1]) << 8); };
		auto size = [&](size_t p)
		{ return static_cast<uint32_t>(word(p)) | (static_cast<uint32_t>(word(p + 2)) << 16); };
		auto tag = [data](size_t p, const char* name)
		{ return std::memcmp(data.data() + p, name, 4) == 0; };
		if (data.size() < 12 || data.size() > ClipLimit || !tag(0, "RIFF") || size(4) != data.size() - 8 || !tag(8, "WAVE"))
			return std::unexpected("Invalid RIFF/WAVE length or header");
		int channels = 0;
		size_t start = 0, count = 0;
		for (size_t p = 12; p < data.size();)
		{
			if (data.size() - p < 8)
				return std::unexpected("Incomplete chunk");
			const size_t n = size(p + 4), body = p + 8;
			if (n > data.size() - body || (n % 2 && n == data.size() - body))
				return std::unexpected("Truncated WAV chunk or pad");
			if (tag(p, "fmt "))
			{
				if (channels || n < 16 || word(body) != 1 || size(body + 4) != 48000 || word(body + 14) != 16)
					return std::unexpected("Expected one PCM16 48 kHz format");
				channels = word(body + 2);
				if ((channels != 1 && channels != 2) || word(body + 12) != 2 * channels || size(body + 8) != 96000u * channels)
					return std::unexpected("Invalid channel layout or byte rate");
			}
			else if (tag(p, "data"))
			{
				if (start || !n)
					return std::unexpected("Invalid WAV data");
				start = body;
				count = n;
			}
			p = body + n + n % 2;
		}
		if (!channels || !start || count % (2 * channels))
			return std::unexpected("Missing or unaligned PCM");
		std::vector<float> samples;
		samples.reserve(count / channels);
		for (size_t i = start; i < start + count; i += 2)
		{
			const float sample = std::bit_cast<int16_t>(static_cast<uint16_t>(word(i))) / 32768.f;
			samples.push_back(sample);
			if (channels == 1)
				samples.push_back(sample);
		}
		return CreateRef<AudioClip>(metadata.ID, metadata.FilePath.filename().string(), std::move(samples));
	}

	Ref<IAsset> AudioSerializer::Load(const Vector<char>& data, const AssetMetadata& metadata)
	{
		auto clip = DecodeWav(std::as_bytes(std::span(data)), metadata);
		if (!clip)
		{
			OPAL_WARN("Audio", "{}", clip.error());
			return nullptr;
		}
		return *clip;
	}
} // namespace Mixture
