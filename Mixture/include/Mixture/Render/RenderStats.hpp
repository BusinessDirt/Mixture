#pragma once

#include "Mixture/Core/Base.hpp"

#include <string>
#include <optional>
#include <cstdint>

namespace Mixture
{
    class FrameArena;
	/**
	 * @brief Data structure holding real-time rendering statistics.
	 */
	struct RenderStatsData
	{
		uint32_t DrawCalls = 0;
		uint32_t VertexCount = 0;
		uint32_t TriangleCount = 0;
		uint32_t RenderPassCount = 0;
        uint32_t ParallelPassCount = 0;

        double RecordingMs = 0;
        double RecordingJoinMs = 0;
        double MaxRecordingQueueMs = 0;
        double PublicationMs = 0;
        std::optional<double> EventToPresentMs;
        size_t WorkerScratchPeakBytes = 0;
        size_t DeclarationPeakBytes = 0;
        size_t DeclarationFallbacks = 0;
        size_t DeclarationExhaustions = 0;
        double SubmissionMs = 0;
        double FrameWaitMs = 0;
        double ImageAcquireMs = 0;
        std::optional<double> GpuMs;
        size_t DescriptorAllocations = 0;
        size_t StagingBytes = 0;
        size_t BarrierCalls = 0;
        size_t NativeStateCalls = 0;
        uint64_t SubmittedFrames = 0;

		float RenderCpuMs = 0.0f;
		size_t TransientAllocations = 0;
		float GraphCompileMs = 0.0f;
		float FrameTimeMs = 0.0f;
		float FPS = 0.0f;

		float VRAMUsageMB = 0.0f;
		float SystemRAMUsageMB = 0.0f;
		bool HasSystemRAMUsage = false;

		std::string GraphicsAPI = "Vulkan 1.3";
	};

	/**
	 * @brief Singleton collector for engine rendering metrics.
	 *
	 * Controlled by OPAL_DIST: in distribution/release builds, all tracking
	 * operations compile into no-ops for optimal runtime performance.
	 */
	class RenderStats
	{
	public:
		RenderStats() = default;
		~RenderStats() = default;

		/** Gets the singleton RenderStats instance. */
		static RenderStats& Get();

#if !defined(OPAL_DIST)
		/** Resets per-frame counters at the start of a new frame. */
		void ResetFrameStats();

        /** Clear graph-local counters without losing command-list prologue barriers. */
        void ResetGraphStats();

        /** Fold one joined recording into this frame on the application thread. */
        void MergeRecording(const RenderStats& worker)
        {
            const auto& data = worker.GetStats();
            m_FrameStats.DrawCalls += data.DrawCalls;
            m_FrameStats.VertexCount += data.VertexCount;
            m_FrameStats.TriangleCount += data.TriangleCount;
            m_FrameStats.RenderPassCount += data.RenderPassCount;
            m_FrameStats.ParallelPassCount += data.RenderPassCount;
            m_FrameStats.BarrierCalls += data.BarrierCalls;
            m_FrameStats.NativeStateCalls += data.NativeStateCalls;
            m_FrameStats.DescriptorAllocations += data.DescriptorAllocations;
        }

        /** Record CPU submit time and the most recently completed GPU duration, if available. */
        void RecordSubmission(double cpuMs, std::optional<double> gpuMs);
        void RecordDescriptorAllocation() { ++m_FrameStats.DescriptorAllocations; }
        void RecordBarrier() { ++m_FrameStats.BarrierCalls; }
        /** Count native graphics bindings and dynamic state setters, excluding per-draw push constants. */
        void RecordStateCall() { ++m_FrameStats.NativeStateCalls; }
        /** Application-thread wall times, including skipped drawables. */
        void RecordAcquisition(double slotMs, double imageMs);
        /** Sum application-thread joins and keep the longest ready-to-start delay per frame. */
        void RecordJoin(double joinMs, double queueMs, size_t scratchBytes);
        void RecordPublication(double ms) { m_FrameStats.PublicationMs = ms; }
        /** Oldest unpresented input callback to return from present, when input was observed. */
        void RecordPresentation(std::optional<double> ms) { m_FrameStats.EventToPresentMs = ms; }
        void RecordDeclarations(const FrameArena& arena);
        void RecordRecording(double cpuMs, double waitMs)
        {
            m_FrameStats.RecordingMs = cpuMs;
            m_FrameStats.FrameWaitMs = waitMs;
        }

        /** Count staging payloads on the publishing thread until its next submission. */
        static void RecordStaging(size_t bytes);

		/** Records a non-indexed draw call. */
		void RecordDraw(uint32_t vertexCount, uint32_t instanceCount = 1);

		/** Records an indexed draw call. */
		void RecordDrawIndexed(uint32_t indexCount, uint32_t instanceCount = 1);

		/** Records a render pass execution. */
		void RecordRenderPass();

		/** Updates timing and framerate metrics. */
		void RecordRendering(float ms, size_t allocations)
		{
			m_FrameStats.RenderCpuMs = ms;
			m_FrameStats.TransientAllocations = allocations;
		}

		void RecordGraphCompile(float ms)
		{
			m_FrameStats.GraphCompileMs = ms;
		}

		void UpdateFrameTiming(float frameTimeMs, float fps);

		/** Sets current graphics API name. */
		void SetGraphicsAPI(std::string apiName);

		/** Sets current memory utilization metrics. */
		void SetMemoryUsage(float vramMB, std::optional<float> ramMB);

		/** Gets current frame statistics data. */
		OPAL_NODISCARD const RenderStatsData& GetStats() const
		{
			return m_FrameStats;
		}

#else
        void MergeRecording(const RenderStats&) {}
		// Compiled out in OPAL_DIST builds for zero performance cost
        void RecordSubmission(double, std::optional<double>) {}
        void RecordDescriptorAllocation() {}
        void RecordBarrier() {}
        void RecordStateCall() {}
        void RecordAcquisition(double, double) {}
        void RecordJoin(double, double, size_t) {}
        void RecordPublication(double) {}
        void RecordPresentation(std::optional<double>) {}
        void RecordDeclarations(const FrameArena&) {}
        void RecordRecording(double, double) {}
        static void RecordStaging(size_t) {}

		inline void ResetFrameStats() {}
        void ResetGraphStats() {}

		inline void RecordDraw(uint32_t, uint32_t = 1) {}

		inline void RecordDrawIndexed(uint32_t, uint32_t = 1) {}

		inline void RecordRenderPass() {}

		inline void RecordRendering(float, size_t) {}

		inline void RecordGraphCompile(float) {}

		inline void UpdateFrameTiming(float, float) {}

		inline void SetGraphicsAPI(std::string) {}

		inline void SetMemoryUsage(float, std::optional<float>) {}

		OPAL_NODISCARD inline RenderStatsData GetStats() const
		{
			return {};
		}
#endif

	private:
		RenderStatsData m_FrameStats{};
	};
} // namespace Mixture
