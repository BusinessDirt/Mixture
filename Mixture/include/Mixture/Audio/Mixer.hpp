#pragma once
#include "Mixture/Audio/AudioClip.hpp"
#include <array>
#include <atomic>
#include <memory>

namespace Mixture
{
	struct VoiceHandle
	{
		size_t Slot = 0;
		uint64_t Generation = 0;

		explicit operator bool() const
		{
			return Generation != 0;
		}
	};

	/** One application producer and one audio consumer. Join the consumer before destruction. */
	class Mixer
	{
	public:
		static constexpr size_t Capacity = 16;
		VoiceHandle Play(Ref<const AudioClip> clip, float gain, bool loop);
		bool Stop(VoiceHandle handle);
		void StopAll();
		void Render(std::span<float> output) noexcept;

	private:
		enum class State : uint32_t
		{
			Free,
			Active,
			Stopping
		};
		static_assert(std::atomic<State>::is_always_lock_free);

		struct Voice
		{
			std::atomic<State> Status{State::Free};
			Ref<const AudioClip> Clip;
			uint64_t Generation = 0;
			size_t Offset = 0;
			float Gain = 0;
			bool Loop = false;
		};

		std::array<Voice, Capacity> m_Voices{};
	};

	/** Owns playback callbacks. Failure leaves the mixer available for offline use. */
	class AudioDevice
	{
	public:
		AudioDevice();
		~AudioDevice();
		bool Start(Mixer& mixer);
		void Stop();

	private:
		struct Impl;
		std::unique_ptr<Impl> m_Impl;
	};
} // namespace Mixture
