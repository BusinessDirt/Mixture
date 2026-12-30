#include "mxpch.hpp"
#include <cstdlib>
#include "Mixture/Render/Graph/RenderGraph.hpp"
#include "Mixture/Render/Graph/ResourceHistory.hpp"
#include "Mixture/Render/RenderStats.hpp"

#include "Mixture/Core/Application.hpp"
#include "Mixture/Render/RHI/IGraphicsContext.hpp"
#include "Mixture/Render/RHI/IGraphicsDevice.hpp"

#include <algorithm>
#include <array>
#include <memory_resource>
#include <filesystem>
#include <fstream>
#include <queue>
#include <unordered_map>
#include <unordered_set>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace Mixture
{
	namespace
	{
		class JSONWriter
		{
		public:
			explicit JSONWriter(std::ostream& output) : m_Output(output) {}

			void BeginObject()
			{
				BeforeValue();
				m_Output << '{';
				m_Contexts.push_back({.ContainerType = Type::Object});
			}

			void EndObject()
			{
				EndContainer('}');
			}

			void BeginArray()
			{
				BeforeValue();
				m_Output << '[';
				m_Contexts.push_back({.ContainerType = Type::Array});
			}

			void EndArray()
			{
				EndContainer(']');
			}

			void Key(std::string_view key)
			{
				auto& context = m_Contexts.back();
				WriteSeparator(context);
				WriteString(key);
				m_Output << ": ";
				context.ExpectingValue = true;
			}

			void String(std::string_view value)
			{
				BeforeValue();
				WriteString(value);
			}

			void Number(uint64_t value)
			{
				BeforeValue();
				m_Output << value;
			}

		private:
			enum class Type
			{
				Object,
				Array
			};

			struct Context
			{
				Type ContainerType;
				bool First = true;
				bool ExpectingValue = false;
			};

			void BeforeValue()
			{
				if (m_Contexts.empty())
					return;
				auto& context = m_Contexts.back();
				if (context.ContainerType == Type::Object && context.ExpectingValue)
				{
					context.ExpectingValue = false;
					return;
				}
				WriteSeparator(context);
			}

			void WriteSeparator(Context& context)
			{
				if (!context.First)
					m_Output << ',';
				m_Output << '\n'
						 << std::string(m_Contexts.size() * 2, ' ');
				context.First = false;
			}

			void EndContainer(char delimiter)
			{
				const bool hadValues = !m_Contexts.back().First;
				m_Contexts.pop_back();
				if (hadValues)
					m_Output << '\n'
							 << std::string(m_Contexts.size() * 2, ' ');
				m_Output << delimiter;
			}

			void WriteString(std::string_view value)
			{
				static constexpr std::string_view HexDigits = "0123456789abcdef";
				m_Output << '"';
				for (const unsigned char character : value)
				{
					switch (character)
					{
					case '"':
						m_Output << "\\\"";
						break;
					case '\\':
						m_Output << "\\\\";
						break;
					case '\b':
						m_Output << "\\b";
						break;
					case '\f':
						m_Output << "\\f";
						break;
					case '\n':
						m_Output << "\\n";
						break;
					case '\r':
						m_Output << "\\r";
						break;
					case '\t':
						m_Output << "\\t";
						break;
					default:
						if (character < 0x20)
						{
							m_Output << "\\u00"
									 << HexDigits[(character >> 4) & 0x0f]
									 << HexDigits[character & 0x0f];
						}
						else
							m_Output << static_cast<char>(character);
					}
				}
				m_Output << '"';
			}

			std::ostream& m_Output;
			Vector<Context> m_Contexts;
		};
	} // namespace

	void RenderGraphAlgorithms::CullPasses(Vector<RGPassNode>& passes, const Vector<RGResourceNode>& resources)
	{
		std::unordered_set<RGResourceHandle::IDType> requiredResources;
		Vector<bool> livePasses(passes.size(), false);

		auto isImported = [&](RGResourceHandle handle) -> bool
		{
			if (!handle.IsValid() || handle.ID >= resources.size())
				return false;
			const RGResourceType type = resources[handle.ID].Type;
			return type == RGResourceType::ImportedTexture || type == RGResourceType::ImportedBuffer;
		};

		auto isRequired = [&](RGResourceHandle handle) -> bool
		{
			return handle.IsValid() && requiredResources.contains(handle.ID);
		};

		for (size_t passIndex = passes.size(); passIndex-- > 0;)
		{
			const auto& pass = passes[passIndex];
			const bool hasWrites = !pass.Writes.empty() || !pass.BufferWrites.empty();

			bool writesImportedResource = false;
			bool producesRequiredResource = false;

			for (const auto& write : pass.Writes)
			{
				writesImportedResource |= isImported(write.Handle);
				producesRequiredResource |= isRequired(write.Handle);
			}
			for (const auto handle : pass.BufferWrites)
			{
				writesImportedResource |= isImported(handle);
				producesRequiredResource |= isRequired(handle);
			}

			const bool isLive = pass.HasSideEffects || !hasWrites ||
								writesImportedResource || producesRequiredResource;
			if (!isLive)
				continue;

			livePasses[passIndex] = true;

			// The latest live writer satisfies the downstream requirement.
			for (const auto& write : pass.Writes)
			{
				requiredResources.erase(write.Handle.ID);
				if (write.LoadOp == RHI::LoadOp::Load)
				{
					requiredResources.insert(write.Handle.ID);
				}
			}
			for (const auto handle : pass.BufferWrites)
			{
				requiredResources.erase(handle.ID);
			}

			for (const auto handle : pass.Reads)
			{
				if (handle.IsValid())
					requiredResources.insert(handle.ID);
			}
		}

		Vector<RGPassNode> culledPasses;
		culledPasses.reserve(passes.size());
		for (size_t passIndex = 0; passIndex < passes.size(); ++passIndex)
		{
			if (livePasses[passIndex])
			{
				culledPasses.push_back(std::move(passes[passIndex]));
			}
		}
		passes = std::move(culledPasses);
	}

	auto RenderGraphAlgorithms::SortPasses(Vector<RGPassNode>& passes, SubmissionPlan* submissions) -> bool
	{
		const size_t passCount = passes.size();
        if (submissions)
        {
            submissions->Batches.clear();
            submissions->Batches.resize(passCount);
        }
		if (passCount < 2)
			return true;

		Vector<Vector<size_t>> adjacencyList(passCount);
		Vector<std::unordered_set<size_t>> adjacencySets(passCount);
		Vector<size_t> inDegree(passCount, 0);

		std::unordered_map<RGResourceHandle::IDType, size_t> lastWriters;
		std::unordered_map<RGResourceHandle::IDType, Vector<size_t>> readersSinceLastWrite;

		auto addDependency = [&](size_t before, size_t after) -> void
		{
			if (before == after)
				return;

			if (adjacencySets[before].insert(after).second)
			{
				adjacencyList[before].push_back(after);
				++inDegree[after];
			}
		};

		auto registerRead = [&](RGResourceHandle handle, size_t passIndex) -> void
		{
			const auto writer = lastWriters.find(handle.ID);
			if (writer != lastWriters.end())
			{
				// Read-after-write (RAW).
				addDependency(writer->second, passIndex);
			}

			auto& readers = readersSinceLastWrite[handle.ID];
			if (std::ranges::find(readers, passIndex) == readers.end())
			{
				readers.push_back(passIndex);
			}
		};

		auto registerWrite = [&](RGResourceHandle handle, size_t passIndex) -> void
		{
			const auto writer = lastWriters.find(handle.ID);
			if (writer != lastWriters.end())
			{
				// Write-after-write (WAW).
				addDependency(writer->second, passIndex);
			}

			auto& readers = readersSinceLastWrite[handle.ID];
			for (const size_t reader : readers)
			{
				// Write-after-read (WAR).
				addDependency(reader, passIndex);
			}
			readers.clear();

			lastWriters[handle.ID] = passIndex;
		};

		for (size_t passIndex = 0; passIndex < passCount; ++passIndex)
		{
			const auto& pass = passes[passIndex];

			for (const auto handle : pass.Reads)
			{
				registerRead(handle, passIndex);
			}
			for (const auto& write : pass.Writes)
			{
				registerWrite(write.Handle, passIndex);
			}
			for (const auto handle : pass.BufferWrites)
			{
				registerWrite(handle, passIndex);
			}
		}

		// Always choose the earliest declared ready pass. This keeps independent
		// passes stable while still honoring every resource dependency.
		std::priority_queue<size_t, Vector<size_t>, std::greater<>> readyPasses;
		for (size_t passIndex = 0; passIndex < passCount; ++passIndex)
		{
			if (inDegree[passIndex] == 0)
				readyPasses.push(passIndex);
		}

		Vector<size_t> sortedIndices;
		sortedIndices.reserve(passCount);

		while (!readyPasses.empty())
		{
			const size_t passIndex = readyPasses.top();
			readyPasses.pop();
			sortedIndices.push_back(passIndex);

			for (const size_t dependentPass : adjacencyList[passIndex])
			{
				if (--inDegree[dependentPass] == 0)
				{
					readyPasses.push(dependentPass);
				}
			}
		}

		if (sortedIndices.size() != passCount)
			return false;

        if (submissions)
        {
            Vector<size_t> batchIndex(passCount);
            for (size_t i = 0; i < passCount; ++i)
                batchIndex[sortedIndices[i]] = i;
            for (const auto producer : sortedIndices)
                for (const auto consumer : adjacencyList[producer])
                    submissions->Batches[batchIndex[consumer]].Predecessors.push_back(batchIndex[producer]);
        }

		Vector<RGPassNode> sortedPasses;
		sortedPasses.reserve(passCount);
		for (const size_t passIndex : sortedIndices)
		{
			sortedPasses.push_back(std::move(passes[passIndex]));
		}
		passes = std::move(sortedPasses);
		return true;
	}

	void RenderGraphAlgorithms::CalculateResourceLifetimes(
		const Vector<RGPassNode>& passes,
		Vector<RGResourceNode>& resources)
	{
		for (auto& resource : resources)
		{
			resource.FirstPassIndex = -1;
			resource.LastPassIndex = -1;
		}

		auto updateResource = [&](RGResourceHandle handle, int32_t passIndex) -> void
		{
			if (!handle.IsValid() || handle.ID >= resources.size())
				return;

			auto& resource = resources[handle.ID];
			if (resource.FirstPassIndex == -1)
				resource.FirstPassIndex = passIndex;
			resource.LastPassIndex = passIndex;
		};

		for (int32_t passIndex = 0; std::cmp_less(passIndex, passes.size()); ++passIndex)
		{
			const auto& pass = passes[passIndex];
			for (const auto handle : pass.Reads)
				updateResource(handle, passIndex);
			for (const auto& write : pass.Writes)
				updateResource(write.Handle, passIndex);
			for (const auto handle : pass.BufferWrites)
				updateResource(handle, passIndex);
		}
	}

	void RenderGraph::Clear()
	{
		m_ReusedPlan = false;
		m_FrameResources.clear();
        m_Imports.clear();
		m_Plan.Passes.clear();
		m_Plan.Resources.clear();
		m_ResourceLookup.clear();
		m_Aliases.clear();
		m_Plan.Releases.clear();
        m_Plan.Submissions.Batches.clear();
		m_Registry.Clear();
        // No GPU-visible storage lives here. Execute joins readers and pins resources separately.
        m_PassAllocator.TryReset(true, {});
		// Note: m_Cache is NOT cleared here, to support persistence across frames.
	}

	void RenderGraph::Compile(QueueMapping queues)
	{
		static const bool disableReuse = std::getenv("MIXTURE_DISABLE_PLAN_REUSE") != nullptr;
		if (disableReuse)
		{
			m_Plan.Compile(queues);
			return;
		}
		// Compare exact, length-prefixed compiler inputs. Render targets,
		// clear values and execution closures come from this frame.
		m_Key.clear();
		auto append = [this](auto value) -> void
		{ m_Key.push_back(static_cast<uint64_t>(value)); };
		append(queues.Graphics);
        append(queues.Compute);
        append(queues.Transfer);
        append(m_Plan.Resources.size());
		for (const auto& node : m_Plan.Resources)
		{
			append(node.Handle.ID);
			append(node.Type);
			append(node.TextureDesc.Width);
			append(node.TextureDesc.Height);
			append(node.TextureDesc.PixelFormat);
			append(node.TextureDesc.InitialState);
			append(node.TextureDesc.Usage);
			append(node.TextureDesc.Samples);
			append(node.BufferDesc.Size);
			append(node.BufferDesc.Usage);
		}

		auto& passes = m_Plan.Passes;
		append(passes.size());
		for (size_t i = 0; i < passes.size(); ++i)
		{
			auto& pass = passes[i];
			pass.RecordingIndex = i;
			append(pass.HasSideEffects);
            append(pass.Queue);
            append(pass.ExplicitUses.size());
            for (const auto& use : pass.ExplicitUses)
            {
                append(use.Resource.ID);
                append(use.Stages);
                append(use.Access);
                append(use.State);
            }
			append(pass.Reads.size());
			for (auto handle : pass.Reads)
				append(handle.ID);
			append(pass.Writes.size());
			for (const auto& write : pass.Writes)
			{
				append(write.Handle.ID);
				append(write.Resolve.ID);
				append(write.ResolveOnly);
				append(write.LoadOp);
				append(write.StoreOp);
			}
			append(pass.BufferWrites.size());
			for (auto handle : pass.BufferWrites)
				append(handle.ID);
		}

		m_ReusedPlan = m_Key == m_Layout.Key;
		if (!m_ReusedPlan)
		{
			m_Plan.Compile(queues);
			CompiledLayout next;
			next.Key = m_Key;
			for (const auto& pass : passes)
				next.Passes.push_back({.RecordingIndex = pass.RecordingIndex, .Barriers = pass.Barriers});
			for (const auto& node : m_Plan.Resources)
				next.Lifetimes.emplace_back(node.FirstPassIndex, node.LastPassIndex);
			next.Releases = m_Plan.Releases;
            next.Submissions = m_Plan.Submissions;
			m_Layout = std::move(next);
			return;
		}

		Vector<RGPassNode> ordered;
		ordered.reserve(m_Layout.Passes.size());
		for (const auto& pass : m_Layout.Passes)
		{
			auto& current = ordered.emplace_back(std::move(passes[pass.RecordingIndex]));
			current.Barriers = pass.Barriers;
		}
		passes.swap(ordered);
		for (size_t i = 0; i < m_Plan.Resources.size(); ++i)
		{
			auto& node = m_Plan.Resources[i];
			node.FirstPassIndex = m_Layout.Lifetimes[i].first;
			node.LastPassIndex = m_Layout.Lifetimes[i].second;
		}
		m_Plan.Releases = m_Layout.Releases;
        m_Plan.Submissions = m_Layout.Submissions;
	}

	void RenderGraph::Execute(RHI::ICommandList* cmdList, RHI::IGraphicsContext* context)
	{
		if (!context)
            throw std::invalid_argument("RenderGraph::Execute requires a graphics context");
        if (!m_Imports.empty())
            throw std::logic_error("Persistent imports require ExecuteBatches");
		if (m_Plan.Releases.size() != m_Plan.Passes.size() || m_Plan.Submissions.Batches.size() != m_Plan.Passes.size())
			throw std::logic_error("Compile the render graph before execution");
		for (const auto& pass : m_Plan.Passes)
        {
            const bool needsNativeBatch = std::any_of(pass.ExplicitUses.begin(), pass.ExplicitUses.end(), [](const RGUsage& use)
            {
                return use.Stages == RGStage::Transfer || (use.Stages | RGStage::Compute) == use.Stages;
            });
            if (pass.Queue != QueueKind::Graphics || needsNativeBatch)
                throw std::logic_error("Use ExecuteBatches for explicit queue pass " + pass.Name);
        }
        auto& stats = cmdList ? cmdList->Stats() : RenderStats::Get();
        stats.ResetGraphStats();
        m_Cache.BeginRecording(context->CompletedFrameSlot());
        // The graph and its allocation cache can be destroyed before submission.
        // Keep recording pins separate from the graph's reusable input list.
        auto pins = m_FrameResources;

		// Realize Resources (Allocation Phase)
		for (const auto& node : m_Plan.Resources)
		{
			if (node.FirstPassIndex < 0)
				continue;

			if (node.Type == RGResourceType::ImportedTexture)
			{
				m_Registry.ImportTexture(node.Handle, node.ExternalTexture);
			}
			else if (node.Type == RGResourceType::ImportedBuffer)
			{
				m_Registry.ImportBuffer(node.Handle, node.ExternalBuffer);
			}
			else if (node.Type == RGResourceType::Texture)
			{
				// Get from Cache
				auto texture = m_Cache.GetOrCreateTexture(node.TextureDesc);
				m_Registry.RegisterTexture(node.Handle, texture.get());
                pins.push_back(std::move(texture));
			}
			else if (node.Type == RGResourceType::Buffer)
			{
				// Get from Cache
				auto buffer = m_Cache.GetOrCreateBuffer(node.BufferDesc);
				m_Registry.RegisterBuffer(node.Handle, buffer.get());
                pins.push_back(std::move(buffer));
			}
		}

        if (cmdList)
            context->RetainRecording(*cmdList, std::move(pins));

        // Resource realization and registry changes stay on the application thread.
        // A worker range sees the same frozen mapping until all its workers join.
        for (size_t first = 0; first < m_Plan.Passes.size();)
        {
            const size_t end = m_ParallelRecording && cmdList ? IndependentEnd(first) : first + 1;
            bool parallel = false;
            if (end - first > 1)
            {
                try
                {
                    parallel = context->RecordParallel(*cmdList, end - first,
                        [this, first](RHI::ICommandList& worker, size_t from, size_t to)
                        {
                            for (size_t i = first + from; i < first + to; ++i)
                            {
                                const auto& pass = m_Plan.Passes[i];
                                worker.Stats().RecordRenderPass();
                                RecordBarriers(&worker, pass.Barriers);
                                RecordPass(pass, &worker);
                            }
                        });
                }
                catch (...)
                {
                    Clear();
                    throw;
                }
            }
            for (; first < end; ++first)
            {
                if (!parallel)
                {
                    const auto& pass = m_Plan.Passes[first];
                    stats.RecordRenderPass();
                    RecordBarriers(cmdList, pass.Barriers);
                    RecordPass(pass, cmdList);
                }
                ReleaseTransientHandles(first);
            }
        }
    }

    size_t RenderGraph::IndependentEnd(size_t first) const
    {
        if (!m_Plan.Passes[first].ParallelRecording)
            return first + 1;
        size_t end = first + 1;
        while (end < m_Plan.Passes.size() && m_Plan.Passes[end].ParallelRecording)
        {
            const auto& dependencies = m_Plan.Submissions.Batches[end].Predecessors;
            if (std::any_of(dependencies.begin(), dependencies.end(), [first](size_t producer) { return producer >= first; }))
                break;
            ++end;
        }
        return end;
    }

    void RenderGraph::ReleaseTransientHandles(size_t passIndex)
    {
        // Logical lifetimes end here. The synchronized slot owns the native objects.
        for (const auto handle : m_Plan.Releases[passIndex])
        {
            if (m_Plan.Resources[handle.ID].Type == RGResourceType::Texture)
                m_Registry.UnregisterTexture(handle);
            else
                m_Registry.UnregisterBuffer(handle);
        }
    }

    void RenderGraph::RecordPass(const RGPassNode& pass, RHI::ICommandList* cmdList) const
    {
		// Run Logic
		if (pass.Execute)
		{
			RHI::RenderingInfo renderingInfo;

			// Setup Render Area from Attachment Writes
			if (!pass.Writes.empty())
			{
				RHI::ITexture* firstTex = m_Registry.GetTexture(pass.Writes[0].Handle);
				if (firstTex)
				{
					renderingInfo.RenderAreaWidth = firstTex->GetWidth();
					renderingInfo.RenderAreaHeight = firstTex->GetHeight();
				}
			}

			// Populate Attachments
			RHI::RenderingAttachment depthAttachmentTemp;
			renderingInfo.DepthAttachment = nullptr;

			for (const auto& write : pass.Writes)
			{
				if (write.ResolveOnly)
					continue;
				// Look up the actual RHI Texture from the handle
				auto texture = m_Registry.GetTexture(write.Handle);

				// Create the attachment struct
				RHI::RenderingAttachment attachment;
				attachment.Image = texture;
				attachment.LoadOp = write.LoadOp;
				attachment.StoreOp = write.StoreOp;

				// Copy Clear Color
				memcpy(attachment.ClearColor, write.ClearColor, sizeof(float) * 4);
				attachment.DepthClearValue = write.DepthClearValue;
				attachment.StencilClearValue = write.StencilClearValue;
				if (write.Resolve.IsValid())
					attachment.Resolve = m_Registry.GetTexture(write.Resolve);

				// Sort into Color vs Depth
				if (IsDepthFormat(texture->GetFormat()))
				{
					depthAttachmentTemp = attachment;
					renderingInfo.DepthAttachment = &depthAttachmentTemp;
				}
				else
				{
					renderingInfo.ColorAttachments.push_back(attachment);
				}
			}

			// Only call BeginRendering if we have attachments
			if (!renderingInfo.ColorAttachments.empty() || renderingInfo.DepthAttachment)
			{
				if (!cmdList)
					throw std::invalid_argument("RenderGraph attachments require a command list");
				uint32_t width = renderingInfo.RenderAreaWidth;
				uint32_t height = renderingInfo.RenderAreaHeight;

				cmdList->BeginRendering(renderingInfo);
				cmdList->SetViewport(0, 0, static_cast<float>(width), static_cast<float>(height));
				cmdList->SetScissor(0, 0, width, height);

				pass.Execute(m_Registry, cmdList); // Draw commands happen here

				cmdList->EndRendering();
			}
			else
			{
				// Just execute without dynamic rendering scope (Compute, Copy, etc.)
				pass.Execute(m_Registry, cmdList);
			}
		}
    }

    void RenderGraph::RecordBarriers(RHI::ICommandList* list, std::span<const RGBarrier> barriers, bool release) const
    {
        if (barriers.empty())
            return;
        if (!list)
            throw std::invalid_argument("RenderGraph pass barriers require a command list");
        // Native barriers are copied during encoding. Each invocation owns a
        // small linear arena and spills to the heap only for large batches.
        std::array<std::byte, 8 * sizeof(RHI::Barrier)> scratch;
        std::pmr::monotonic_buffer_resource arena(scratch.data(), scratch.size());
        std::pmr::vector<RHI::Barrier> resolved(&arena);
        resolved.reserve(barriers.size());
        for (const auto& barrier : barriers)
        {
            const auto type = m_Plan.Resources.at(barrier.Resource.ID).Type;
            const bool texture = type == RGResourceType::Texture || type == RGResourceType::ImportedTexture;
            resolved.push_back({texture ? nullptr : m_Registry.GetBuffer(barrier.Resource),
                                texture ? m_Registry.GetTexture(barrier.Resource) : nullptr,
                                barrier.Before, barrier.After, barrier.SourceStages, barrier.DestinationStages,
                                barrier.SourceQueue, barrier.DestinationQueue, release});
        }
        list->Barriers(resolved);
    }

    Vector<RHI::QueueToken> RenderGraph::ExecuteBatches(RHI::IGraphicsContext& context)
    {
        const auto& batches = m_Plan.Submissions.Batches;
        if (batches.size() != m_Plan.Passes.size() || batches.size() != m_Plan.Releases.size())
            throw std::logic_error("Compile before submitting batches");

        ResourceHandoffs handoffs(context.Queues());
        for (const auto& [index, import] : m_Imports)
            if (!import.Identity->Last && import.Initial && m_Plan.Resources.at(index).FirstPassIndex >= 0)
                handoffs.ValidateExternal(*import.Initial, m_Plan.Resources[index], context);
        if (!m_Imports.empty())
            context.FlushUploads();

        Vector<Vector<RGBarrier>> incoming;
        Vector<Vector<QueueWait>> waits(batches.size());
        std::unordered_set<const RHI::ResourceHistory*> seen;
        for (size_t i = 0; i < batches.size(); ++i)
        {
            auto& barriers = incoming.emplace_back(m_Plan.Passes[i].Barriers);
            for (const auto& use : batches[i].Uses)
            {
                const auto& node = m_Plan.Resources.at(use.Resource.ID);
                if (node.Type == RGResourceType::Texture && node.TextureDesc.InitialState != RHI::ResourceState::Undefined)
                    throw std::invalid_argument("Fresh batch textures must start in Undefined state");
                if (node.Type != RGResourceType::ImportedTexture && node.Type != RGResourceType::ImportedBuffer)
                    continue;
                const auto import = m_Imports.find(use.Resource.ID);
                if (import == m_Imports.end())
                    throw std::invalid_argument("Offscreen batch imports require shared ownership");
                if (node.FirstPassIndex != static_cast<int32_t>(i))
                    continue;
                const auto& [id, initial] = import->second;
                if (!seen.insert(id.get()).second)
                    throw std::invalid_argument("Import each allocation once per graph");
                auto it = std::find_if(barriers.begin(), barriers.end(), [&](const RGBarrier& barrier)
                {
                    return barrier.Resource == use.Resource;
                });
                if (it == barriers.end())
                    throw std::logic_error("Missing first transition for persistent import");
                handoffs.Resolve(id, initial, *it, waits[i]);
            }
        }

        Vector<RHI::CommandBatch> commands;
        const auto prefix = handoffs.Sources.size();
        commands.reserve(prefix + batches.size());
        auto release = [this](const Vector<RGBarrier>& barriers)
        {
            for (const auto& barrier : barriers)
                if (auto it = m_Imports.find(barrier.Resource.ID); it != m_Imports.end())
                    it->second.Identity->Released = true;
        };
        for (const auto& source : handoffs.Sources)
        {
            commands.push_back({source.Queue, source.Physical, false, {},
                [this, &source](RHI::ICommandList& list) { RecordBarriers(&list, source.Releases, true); },
                [release, &source](RHI::QueueToken) { release(source.Releases); }});
        }
        for (size_t i = 0; i < batches.size(); ++i)
        {
            const auto& batch = batches[i];
            for (auto wait : batch.Waits)
                waits[i].push_back({prefix + wait.Producer, wait.Stages});
            const auto compute = std::any_of(batch.Uses.begin(), batch.Uses.end(), [](const RGUsage& use)
            {
                return (use.Stages | RGStage::Compute) == use.Stages;
            });
            commands.push_back({m_Plan.Passes[i].Queue, batch.PhysicalQueue, compute, std::move(waits[i]),
                [this, i, &incoming](RHI::ICommandList& list)
                {
                    const auto& pass = m_Plan.Passes[i];
                    list.Stats().RecordRenderPass();
                    RecordBarriers(&list, incoming[i]);
                    RecordPass(pass, &list);
                    RecordBarriers(&list, m_Plan.Submissions.Batches[i].Releases, true);
                    ReleaseTransientHandles(i);
                },
                [this, &batch, release](RHI::QueueToken token)
                {
                    for (const auto& use : batch.Uses)
                        if (auto it = m_Imports.find(use.Resource.ID); it != m_Imports.end())
                            RHI::ResourceHistory::Export(it->second.Identity,
                                {use.State, use.Stages, use.Access, batch.PhysicalQueue}, token);
                    release(batch.Releases);
                }});
        }

        // Allocate independent transient storage for the batch set. Reusing
        // a different graph's cached slot can inherit the wrong queue owner.
        auto retained = m_FrameResources;
        for (const auto& node : m_Plan.Resources)
        {
            if (node.FirstPassIndex < 0)
                continue;
            if (node.Type == RGResourceType::Buffer)
            {
                auto buffer = context.GetDevice().CreateBuffer(node.BufferDesc);
                if (!buffer)
                    throw std::runtime_error("Cannot allocate batch buffer " + node.Name);
                m_Registry.RegisterBuffer(node.Handle, buffer.get());
                retained.push_back(std::move(buffer));
            }
            else if (node.Type == RGResourceType::Texture)
            {
                auto texture = context.GetDevice().CreateTexture(node.TextureDesc);
                if (!texture)
                    throw std::runtime_error("Cannot allocate batch texture " + node.Name);
                m_Registry.RegisterTexture(node.Handle, texture.get());
                retained.push_back(std::move(texture));
            }
        }
        RenderStats::Get().ResetGraphStats();
        auto tokens = context.Submit(commands, std::move(retained));
        tokens.erase(tokens.begin(), tokens.begin() + prefix);
        return tokens;
    }

    auto RenderGraph::ImportResource(const std::string& name, const RHI::FrameLease& frame) -> RGResourceHandle
    {
        const auto handle = ImportResource(name, frame.Image());
        m_Plan.Resources.at(handle.ID).TextureDesc.InitialState = RHI::ResourceState::RenderTarget;
        return handle;
    }

    auto RenderGraph::ImportResource(const std::string& name, RHI::ITexture* resource) -> RGResourceHandle
	{
		if (m_ResourceLookup.contains(name))
			throw std::invalid_argument("Render graph resource name already exists: " + name);

		if (!resource)
			throw std::invalid_argument("Cannot import a null render-graph texture");
		const RGResourceHandle handle = NextResourceHandle();

		RGResourceNode node;
		node.Handle = handle;
		node.Name = name;
		node.Type = RGResourceType::ImportedTexture;

		node.TextureDesc.Width = resource->GetWidth();
		node.TextureDesc.Height = resource->GetHeight();
		node.TextureDesc.PixelFormat = resource->GetFormat();
		node.TextureDesc.Samples = resource->GetSampleCount();
		node.TextureDesc.InitialState = RHI::ResourceState::Undefined; // Batch history patches the frame-local transition.

		node.ExternalTexture = resource;

		m_Plan.Resources.push_back(node);
		m_ResourceLookup.try_emplace(name, handle);
		m_Registry.ImportTexture(handle, resource);

		return handle;
	}

	auto RenderGraph::ImportResource(const std::string& name, RHI::IBuffer* resource) -> RGResourceHandle
	{
		if (m_ResourceLookup.contains(name))
			throw std::invalid_argument("Render graph resource name already exists: " + name);

		if (!resource)
			throw std::invalid_argument("Cannot import a null render-graph buffer");
		const RGResourceHandle handle = NextResourceHandle();

		RGResourceNode node;
		node.Handle = handle;
		node.Name = name;
		node.Type = RGResourceType::ImportedBuffer;

		node.BufferDesc.Size = resource->GetSize();
		node.BufferDesc.Usage = resource->GetUsage();

		node.ExternalBuffer = resource;

		m_Plan.Resources.push_back(node);
		m_ResourceLookup.try_emplace(name, handle);
		m_Registry.ImportBuffer(handle, resource);

		return handle;
	}

	auto RenderGraph::CreateResource(const std::string& name, const RHI::TextureDesc& desc) -> RGResourceHandle
	{
		if (m_ResourceLookup.contains(name))
			throw std::invalid_argument("Render graph resource name already exists: " + name);

		const RGResourceHandle handle = NextResourceHandle();

		RGResourceNode node;
		node.Handle = handle;
		node.Name = name;
		node.Type = RGResourceType::Texture;
		node.TextureDesc = desc;

		m_Plan.Resources.push_back(node);
		m_ResourceLookup.try_emplace(name, handle);
		return handle;
	}

	auto RenderGraph::CreateResource(const std::string& name, const RHI::BufferDesc& desc) -> RGResourceHandle
	{
		if (m_ResourceLookup.contains(name))
			throw std::invalid_argument("Render graph resource name already exists: " + name);

		const RGResourceHandle handle = NextResourceHandle();

		if (m_ResourceLookup.contains(name))
			throw std::invalid_argument("Render graph resource name already exists: " + name);
		RGResourceNode node;
		node.Handle = handle;
		node.Name = name;
		node.Type = RGResourceType::Buffer;
		node.BufferDesc = desc;

		m_Plan.Resources.push_back(node);
		m_ResourceLookup.try_emplace(name, handle);
		return handle;
	}

	void RenderGraph::AddAlias(std::string aliasName, std::string targetName)
	{
		m_Aliases[std::move(aliasName)] = std::move(targetName);
	}

	void RenderGraph::ClearAliases()
	{
		m_Aliases.clear();
	}

	auto RenderGraph::GetResource(const std::string& name) const -> RGResourceHandle
	{
		std::string current = name;
		auto aliasIt = m_Aliases.find(current);
		size_t remaining = m_Aliases.size();
		while (aliasIt != m_Aliases.end())
		{
			if (!remaining--)
				throw std::logic_error("Cyclic render graph alias: " + name);
			current = aliasIt->second;
			aliasIt = m_Aliases.find(current);
		}

		const auto resource = m_ResourceLookup.find(current);
		if (resource != m_ResourceLookup.end())
			return resource->second;

		OPAL_ERROR("Core/RenderGraph", "Resource not found: %s", name.c_str());
		return {};
	}

	auto RenderGraph::GetTextureDesc(RGResourceHandle handle) const -> const RHI::TextureDesc&
	{
		if (!handle.IsValid() || handle.ID >= m_Plan.Resources.size())
			throw std::out_of_range("Invalid render-graph texture handle");
		const auto type = m_Plan.Resources[handle.ID].Type;
		if (type != RGResourceType::Texture && type != RGResourceType::ImportedTexture)
			throw std::invalid_argument("Render-graph handle does not refer to a texture");
		return m_Plan.Resources[handle.ID].TextureDesc;
	}

	auto RenderGraph::GetBufferDesc(RGResourceHandle handle) const -> const RHI::BufferDesc&
	{
		if (!handle.IsValid() || handle.ID >= m_Plan.Resources.size())
			throw std::out_of_range("Invalid render-graph buffer handle");
		const auto type = m_Plan.Resources[handle.ID].Type;
		if (type != RGResourceType::Buffer && type != RGResourceType::ImportedBuffer)
			throw std::invalid_argument("Render-graph handle does not refer to a buffer");
		return m_Plan.Resources[handle.ID].BufferDesc;
	}

	auto RenderGraph::GetResourceNode(RGResourceHandle handle) const -> const RGResourceNode&
	{
		if (!handle.IsValid() || handle.ID >= m_Plan.Resources.size())
			throw std::out_of_range("Invalid render-graph resource handle");
		return m_Plan.Resources[handle.ID];
	}

	void RenderGraph::AddTextureUsage(RGResourceHandle handle, RHI::TextureUsage usage)
	{
		if (!handle.IsValid() || handle.ID >= m_Plan.Resources.size())
			throw std::out_of_range("Invalid render-graph resource handle");
		auto& node = m_Plan.Resources[handle.ID];
		if (node.Type != RGResourceType::Texture && node.Type != RGResourceType::ImportedTexture)
			throw std::invalid_argument("Cannot add texture usage to a buffer resource");
		node.TextureDesc.Usage |= usage;
	}

	auto RenderGraph::NextResourceHandle() const -> RGResourceHandle
	{
		const RGResourceHandle handle = RGResourceHandle::FromIndex(m_Plan.Resources.size());
		if (!handle.IsValid())
			throw std::overflow_error("Render graph exhausted its resource handle space");
		return handle;
	}

	auto RenderGraph::DumpDiagnostics(const std::filesystem::path& outputPath) const -> bool
	{
		std::error_code error;
		const auto parentPath = outputPath.parent_path();
		if (!parentPath.empty())
		{
			std::filesystem::create_directories(parentPath, error);
			if (error)
				return false;
		}

		std::ofstream out(outputPath, std::ios::trunc);
		if (!out)
			return false;

		JSONWriter json(out);
		json.BeginObject();
		json.Key("resources");
		json.BeginArray();
		for (size_t i = 0; i < m_Plan.Resources.size(); ++i)
		{
			const auto& resource = m_Plan.Resources[i];
			const std::string name = resource.Name.empty() ? "Res_" + std::to_string(i) : resource.Name;
			const bool isTexture = resource.Type == RGResourceType::Texture ||
								   resource.Type == RGResourceType::ImportedTexture;
			json.BeginObject();
			json.Key("id");
			json.Number(i);
			json.Key("name");
			json.String(name);
			json.Key("type");
			json.String(isTexture ? "Texture" : "Buffer");
			json.EndObject();
		}
		json.EndArray();

		json.Key("passes");
		json.BeginArray();
		for (size_t i = 0; i < m_Plan.Passes.size(); ++i)
		{
			const auto& pass = m_Plan.Passes[i];
			json.BeginObject();
			json.Key("id");
			json.Number(i);
			json.Key("name");
			json.String(pass.Name);
			json.Key("barriers");
			json.BeginArray();
			for (const auto& barrier : pass.Barriers)
			{
				json.BeginObject();
				json.Key("res");
				json.Number(barrier.Resource.ID);
				json.Key("from");
				json.String(RHI::ToString(barrier.Before));
				json.Key("to");
				json.String(RHI::ToString(barrier.After));
				json.EndObject();
			}
			json.EndArray();

			json.Key("writes");
			json.BeginArray();
			for (const auto& write : pass.Writes)
				json.Number(write.Handle.ID);
			json.EndArray();

			json.Key("reads");
			json.BeginArray();
			for (const auto read : pass.Reads)
				json.Number(read.ID);
			json.EndArray();
			json.EndObject();
		}
		json.EndArray();
		json.EndObject();
		out << '\n';

		if (!out)
			return false;
		OPAL_LOG_DEBUG("Core/RenderGraph", "Dumped graph diagnostics to '{}'", outputPath.string());
		return true;
	}
} // namespace Mixture
