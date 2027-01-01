#pragma once

namespace Mixture
{
	class Window;

	/** Owner-thread snapshot. Stick Y follows GLFW (down positive). */
	struct PadSample
	{
		int Device = -1;
		bool Connected = false;
		float X = 0, Y = 0;
		bool Trigger = false;
	};

	struct ActionState
	{
		float MoveX = 0, MoveY = 0;
		bool TriggerPressed = false;
	};

	/** Sample once per outer frame. Trigger edges survive until the first simulation tick. */
	class Actions
	{
	public:
		void Sample(const PadSample& pad, bool captured);
		void Poll(const Window& window, bool captured);
		ActionState ConsumeTick();

	private:
		ActionState m_State{};
		int m_Device = -1;
		bool m_Held = false, m_Blocked = false;
	};
} // namespace Mixture
