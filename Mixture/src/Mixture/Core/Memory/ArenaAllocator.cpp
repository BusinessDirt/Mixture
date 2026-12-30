#include "mxpch.hpp"
#include "Mixture/Core/Memory/ArenaAllocator.hpp"

#include <cstdlib>
#include <memory>
#include <new>

namespace Mixture
{
	ArenaAllocator::ArenaAllocator(size_t size)
		: m_TotalSize(size)
	{
		if (size == 0)
			throw std::invalid_argument("ArenaAllocator size must be greater than zero");
		std::unique_ptr<void, decltype(&std::free)> storage(std::malloc(m_TotalSize), &std::free);
		if (!storage)
			throw std::bad_alloc();
		OPAL_INFO("Core/Memory", "Initialized Arena Allocator with {}KB of space", (m_TotalSize / 1024.0f));
		m_Start = storage.release();
		m_Current = m_Start;
	}

	ArenaAllocator::~ArenaAllocator()
	{
		std::free(m_Start);
	}

	void ArenaAllocator::Reset()
	{
		m_Current = m_Start;
	}
} // namespace Mixture
