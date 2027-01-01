#include "mxpch.hpp"
#include "Mixture/Input/Actions.hpp"
#include "Mixture/Core/Window.hpp"
#include <GLFW/glfw3.h>
#include <algorithm>
#include <cmath>

namespace Mixture
{
	void Actions::Sample(const PadSample& pad, bool captured)
	{
		const bool changed = m_Device != -1 && m_Device != pad.Device;
		m_Device = pad.Connected ? pad.Device : -1;
		if (changed || captured || !pad.Connected)
		{
			m_State = {};
			m_Blocked = m_Blocked || m_Held || pad.Trigger;
			m_Held = false;
			if (captured || !pad.Connected)
				return;
		}
		if (!pad.Trigger)
			m_Blocked = false;
		if (pad.Trigger && !m_Held && !m_Blocked)
			m_State.TriggerPressed = true;
		m_Held = pad.Trigger;
		m_State.MoveX = m_State.MoveY = 0;
		if (!std::isfinite(pad.X) || !std::isfinite(pad.Y))
			return;
		const float x = std::clamp(pad.X, -1.f, 1.f), y = -std::clamp(pad.Y, -1.f, 1.f);
		const float length = std::hypot(x, y);
		constexpr float dead = .15f;
		if (length > dead)
		{
			const float scale = (std::min(length, 1.f) - dead) / ((1.f - dead) * length);
			m_State.MoveX = x * scale;
			m_State.MoveY = y * scale;
		}
	}

	ActionState Actions::ConsumeTick()
	{
		auto result = m_State;
		m_State.TriggerPressed = false;
		return result;
	}

	void Actions::Poll(const Window& window, bool captured)
	{
		auto* handle = static_cast<GLFWwindow*>(window.GetNativeWindow());
		// Reconcile every pump without taking over GLFW's process-wide joystick callback.
		PadSample pad;
		for (int id = GLFW_JOYSTICK_1; id <= GLFW_JOYSTICK_LAST; ++id)
		{
			GLFWgamepadstate state{};
			if (glfwGetGamepadState(id, &state))
			{
				pad = {id, true, state.axes[GLFW_GAMEPAD_AXIS_LEFT_X], state.axes[GLFW_GAMEPAD_AXIS_LEFT_Y], state.buttons[GLFW_GAMEPAD_BUTTON_A] == GLFW_PRESS};
				break;
			}
		}
		const auto down = [handle](int key)
		{ return glfwGetKey(handle, key) == GLFW_PRESS; };
		const int x = down(GLFW_KEY_D) - down(GLFW_KEY_A), y = down(GLFW_KEY_S) - down(GLFW_KEY_W);
		if (!pad.Connected)
			pad = {GLFW_JOYSTICK_LAST + 1, true};
		if (x || y)
		{
			pad.X = static_cast<float>(x);
			pad.Y = static_cast<float>(y);
		}
		pad.Trigger |= down(GLFW_KEY_SPACE);
		Sample(pad, captured || !glfwGetWindowAttrib(handle, GLFW_FOCUSED));
	}
} // namespace Mixture
