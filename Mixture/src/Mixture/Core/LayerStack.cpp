#include "mxpch.hpp"
#include "Mixture/Core/LayerStack.hpp"
#include "Mixture/Core/FrameClock.hpp"

#include <algorithm>
#include <ranges>
#include <stdexcept>

namespace Mixture
{
    void LayerStack::DispatchFixedUpdate(TickInput& input) const
    {
        for (const auto& layer : m_Layers)
            layer->OnFixedUpdate(static_cast<float>(FrameClock::TickSeconds), input);
        input.EndTick();
    }

	LayerStack::~LayerStack()
	{
		Shutdown();
	}

	void LayerStack::Shutdown()
	{
		for (const auto& layer : m_Layers)
			layer->OnDetach();
		m_Layers.clear();
		m_LayerInsertIndex = 0;
	}

	auto LayerStack::PushLayer(Scope<Layer> layer) -> Layer&
	{
		if (!layer)
			throw std::invalid_argument("Cannot push a null layer");
		Layer& result = *layer;
		m_Layers.emplace(m_Layers.begin() + m_LayerInsertIndex, std::move(layer));
		m_LayerInsertIndex++;
		result.m_Attachment = m_NextAttachment++;
		result.OnAttach();
		return result;
	}

	auto LayerStack::PushOverlay(Scope<Layer> layer) -> Layer&
	{
		if (!layer)
			throw std::invalid_argument("Cannot push a null overlay");
		Layer& result = *layer;
		m_Layers.emplace_back(std::move(layer));
		result.m_Attachment = m_NextAttachment++;
		result.OnAttach();
		return result;
	}

	void LayerStack::Dispatch(Event& event)
	{
		if (event.Handled)
			return;
		Vector<uint64_t> recipients;
		recipients.reserve(m_Layers.size());
		for (const auto& layer : std::views::reverse(m_Layers))
			recipients.push_back(layer->m_Attachment);

		for (auto id : recipients)
		{
			if (event.Handled)
				break;
			const auto current = std::ranges::find(m_Layers, id, &Layer::m_Attachment);
			if (current != end())
				(*current)->OnEvent(event);
		}
	}

	auto LayerStack::PopLayer(Layer* layer) -> Scope<Layer>
	{
		if (const auto it = std::ranges::find(m_Layers, layer, &Scope<Layer>::get);
			it != m_Layers.end() && it < m_Layers.begin() + m_LayerInsertIndex)
		{
			layer->OnDetach();
			Scope<Layer> removed = std::move(*it);
			m_Layers.erase(it);
			m_LayerInsertIndex--;
			return removed;
		}
		return nullptr;
	}

	auto LayerStack::PopOverlay(Layer* layer) -> Scope<Layer>
	{
		if (const auto it = std::ranges::find(m_Layers, layer, &Scope<Layer>::get);
			it != m_Layers.end() && it >= m_Layers.begin() + m_LayerInsertIndex)
		{
			layer->OnDetach();
			Scope<Layer> removed = std::move(*it);
			m_Layers.erase(it);
			return removed;
		}
		return nullptr;
	}
} // namespace Mixture
