#include "mxpch.hpp"
#include "Mixture/Audio/Mixer.hpp"
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#define MA_NO_NULL
#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>

namespace Mixture
{
	struct AudioDevice::Impl
	{
		ma_device Device{};
	};

	AudioDevice::AudioDevice() = default;

	AudioDevice::~AudioDevice()
	{
		Stop();
	}

	bool AudioDevice::Start(Mixer& mixer)
	{
		Stop();
		auto device = std::make_unique<Impl>();
		auto config = ma_device_config_init(ma_device_type_playback);
		config.playback.format = ma_format_f32;
		config.playback.channels = 2;
		config.sampleRate = 48000;
		config.pUserData = &mixer;
		config.dataCallback = [](ma_device* source, void* output, const void*, ma_uint32 frames)
		{
			static_cast<Mixer*>(source->pUserData)->Render({static_cast<float*>(output), size_t(frames) * 2});
		};
		if (ma_device_init(nullptr, &config, &device->Device) != MA_SUCCESS)
			return false;
		m_Impl = std::move(device);
		if (ma_device_start(&m_Impl->Device) == MA_SUCCESS)
			return true;
		Stop();
		return false;
	}

	void AudioDevice::Stop()
	{
		if (m_Impl)
		{
			ma_device_uninit(&m_Impl->Device);
			m_Impl.reset();
		}
	}
} // namespace Mixture
