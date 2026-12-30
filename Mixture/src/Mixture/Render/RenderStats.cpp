#include "mxpch.hpp"
#include "Mixture/Core/Memory/FrameArena.hpp"
#include <algorithm>
#include "Mixture/Render/RenderStats.hpp"

namespace Mixture
{
	auto RenderStats::Get() -> RenderStats&
	{
		static RenderStats instance;
		return instance;
	}

#if !defined(OPAL_DIST)
    static thread_local size_t s_StagingBytes = 0;

    void RenderStats::RecordAcquisition(double slotMs, double imageMs)
    {
        m_FrameStats.FrameWaitMs = slotMs;
        m_FrameStats.ImageAcquireMs = imageMs;
    }

    void RenderStats::RecordJoin(double joinMs, double queueMs, size_t scratchBytes)
    {
        m_FrameStats.RecordingJoinMs += joinMs;
        m_FrameStats.MaxRecordingQueueMs = std::max(m_FrameStats.MaxRecordingQueueMs, queueMs);
        m_FrameStats.WorkerScratchPeakBytes = std::max(m_FrameStats.WorkerScratchPeakBytes, scratchBytes);
    }

    void RenderStats::RecordDeclarations(const FrameArena& arena)
    {
        m_FrameStats.DeclarationPeakBytes = arena.PeakBytes();
        m_FrameStats.DeclarationFallbacks = arena.FallbackCount();
        m_FrameStats.DeclarationExhaustions = arena.Exhaustions();
    }

    void RenderStats::RecordStaging(size_t bytes)
    {
        s_StagingBytes += bytes;
    }

    void RenderStats::RecordSubmission(double cpuMs, std::optional<double> gpuMs)
    {
        m_FrameStats.SubmissionMs = cpuMs;
        m_FrameStats.GpuMs = gpuMs;
        m_FrameStats.StagingBytes = s_StagingBytes;
        s_StagingBytes = 0;
        ++m_FrameStats.SubmittedFrames;
    }

	void RenderStats::ResetFrameStats()
	{
        m_FrameStats.RecordingJoinMs = 0;
        m_FrameStats.MaxRecordingQueueMs = 0;
        m_FrameStats.DescriptorAllocations = 0;
        m_FrameStats.BarrierCalls = 0;
        m_FrameStats.NativeStateCalls = 0;
        ResetGraphStats();
    }

    void RenderStats::ResetGraphStats()
    {
		m_FrameStats.DrawCalls = 0;
		m_FrameStats.VertexCount = 0;
		m_FrameStats.TriangleCount = 0;
		m_FrameStats.RenderPassCount = 0;
        m_FrameStats.ParallelPassCount = 0;
	}

	void RenderStats::RecordDraw(uint32_t vertexCount, uint32_t instanceCount)
	{
		m_FrameStats.DrawCalls++;
		m_FrameStats.VertexCount += vertexCount * instanceCount;
		m_FrameStats.TriangleCount += (vertexCount / 3) * instanceCount;
	}

	void RenderStats::RecordDrawIndexed(uint32_t indexCount, uint32_t instanceCount)
	{
		m_FrameStats.DrawCalls++;
		m_FrameStats.VertexCount += indexCount * instanceCount;
		m_FrameStats.TriangleCount += (indexCount / 3) * instanceCount;
	}

	void RenderStats::RecordRenderPass()
	{
		m_FrameStats.RenderPassCount++;
	}

	void RenderStats::UpdateFrameTiming(float frameTimeMs, float fps)
	{
		m_FrameStats.FrameTimeMs = frameTimeMs;
		m_FrameStats.FPS = fps;
	}

	void RenderStats::SetGraphicsAPI(std::string apiName)
	{
		m_FrameStats.GraphicsAPI = std::move(apiName);
	}

	void RenderStats::SetMemoryUsage(float vramMB, std::optional<float> ramMB)
	{
		m_FrameStats.VRAMUsageMB = vramMB;
		m_FrameStats.HasSystemRAMUsage = ramMB.has_value();
		m_FrameStats.SystemRAMUsageMB = ramMB.value_or(0.0f);
	}
#endif
} // namespace Mixture
