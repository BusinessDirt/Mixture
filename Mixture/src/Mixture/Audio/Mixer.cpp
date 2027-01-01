#include "mxpch.hpp"
#include "Mixture/Audio/Mixer.hpp"
#include <algorithm>
#include <cmath>

namespace Mixture
{
	VoiceHandle Mixer::Play(Ref<const AudioClip> clip, float gain, bool loop)
	{
		if (!clip || clip->Samples.empty() || clip->Samples.size() % 2 || !std::isfinite(gain))
			return {};
		for (size_t i = 0; i < Capacity; ++i)
		{
			auto& v = m_Voices[i];
			if (v.Status.load() != State::Free)
				continue;
			// Only the owner thread drops old references, after the consumer publishes Free.
			v.Clip = std::move(clip);
			v.Offset = 0;
			v.Gain = std::clamp(gain, 0.f, 1.f);
			v.Loop = loop;
			if (++v.Generation == 0)
				++v.Generation;
			v.Status.store(State::Active);
			return {i, v.Generation};
		}
		return {};
	}

	bool Mixer::Stop(VoiceHandle handle)
	{
		if (!handle || handle.Slot >= Capacity)
			return false;
		auto& v = m_Voices[handle.Slot];
		auto expected = State::Active;
		return handle.Generation == v.Generation && v.Status.compare_exchange_strong(expected, State::Stopping);
	}

	void Mixer::StopAll()
	{
		for (size_t i = 0; i < Capacity; ++i)
			Stop({i, m_Voices[i].Generation});
	}

	void Mixer::Render(std::span<float> output) noexcept
	{
		std::ranges::fill(output, 0.f);
		for (auto& v : m_Voices)
		{
			auto status = v.Status.load();
			if (status == State::Free)
				continue;
			if (status == State::Stopping)
			{
				v.Status.store(State::Free);
				continue;
			}
			const auto& samples = v.Clip->Samples;
			for (auto& sample : output.first(output.size() / 2 * 2))
			{
				sample += samples[v.Offset++] * v.Gain;
				if (v.Offset == samples.size())
				{
					if (!v.Loop)
					{
						v.Status.store(State::Free);
						break;
					}
					v.Offset = 0;
				}
			}
		}
		for (auto& sample : output)
			sample = std::clamp(sample, -1.f, 1.f);
	}
} // namespace Mixture
