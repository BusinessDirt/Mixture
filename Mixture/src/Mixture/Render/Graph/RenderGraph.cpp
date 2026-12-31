#include "mxpch.hpp"
#include "Mixture/Render/Graph/TransientPlan.hpp"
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
        m_Plan.Plan.reset();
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

    void RenderGraph::Compile(QueueMapping queues, uint64_t capabilityEpoch)
    {
        m_Timings = {};
        if (!m_Plan.Passes.empty() || !m_Plan.Resources.empty())
            m_Timings.Declaration = m_DeclarationTimer.ElapsedMillis();
        m_Plan = m_Plans.Resolve(m_Plan, queues, capabilityEpoch, m_Timings, m_ReusedPlan);
    }

    void RenderGraph::Execute(RHI::ICommandList* cmdList, RHI::IGraphicsContext* context)
    {
        if (!context)
            throw std::invalid_argument("RenderGraph::Execute requires a graphics context");
        ExecuteFrame(m_Plan, *context, Execution::Borrowed, cmdList, nullptr);
    }

    Vector<Ref<void>> RenderGraph::Realize(RHI::IGraphicsContext& context, bool pooled)
    {
        if (pooled)
            m_Cache.BeginRecording(context.CompletedFrameSlot());
        // The graph and its allocation cache can be destroyed before submission.
        // Keep recording pins separate from the graph's reusable input list.
        auto pins = m_FrameResources;

        m_Activations.clear();
        Vector<Ref<RHI::ITexture>> regions;
        if (pooled && m_ReuseColorImages && m_Cache.SupportsColorImageReuse())
        {
            const auto plan = PlanRegions(*m_Plan.Plan, {true});
            m_Activations.resize(m_Plan.Resources.size());
            regions.resize(m_Plan.Resources.size());
            Vector<size_t> group(regions.size(), SIZE_MAX);
            Vector<Vector<RGResourceHandle>> occupants;
            for (const auto& [previous, next] : plan.Aliases)
            {
                if (group[previous.ID] == SIZE_MAX)
                {
                    group[previous.ID] = occupants.size();
                    occupants.push_back({previous});
                }
                group[next.ID] = group[previous.ID];
                occupants[group[next.ID]].push_back(next);
            }
            for (const auto& handles : occupants)
            {
                const auto& desc = m_Plan.Resources[handles.front().ID].TextureDesc;
                auto region = m_Cache.GetColorRegion(desc, handles.size());
                if (!region)
                    continue;
                for (size_t index = 0; index < handles.size(); ++index)
                {
                    const auto id = handles[index].ID;
                    // Every recording pin owns the entire region, including sibling images.
                    regions[id] = Ref<RHI::ITexture>(region, region->Images.at(index).get());
                    m_Activations[id] = index != 0;
                }
            }
        }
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
                auto texture = !regions.empty() && regions[node.Handle.ID] ? regions[node.Handle.ID] :
                    pooled ? m_Cache.GetOrCreateTexture(node.TextureDesc) :
                    context.GetDevice().CreateTexture(node.TextureDesc);
                if (!texture)
                    throw std::runtime_error("Cannot allocate graph texture " + node.Name);
                m_Registry.RegisterTexture(node.Handle, texture.get());
                pins.push_back(std::move(texture));
            }
            else if (node.Type == RGResourceType::Buffer)
            {
                auto buffer = pooled ? m_Cache.GetOrCreateBuffer(node.BufferDesc) :
                    context.GetDevice().CreateBuffer(node.BufferDesc);
                if (!buffer)
                    throw std::runtime_error("Cannot allocate graph buffer " + node.Name);
                m_Registry.RegisterBuffer(node.Handle, buffer.get());
                pins.push_back(std::move(buffer));
            }
        }

        return pins;
    }

    void RenderGraph::RecordOne(size_t index, RHI::ICommandList* list, std::span<const RGBarrier> incoming) const
    {
        (list ? list->Stats() : RenderStats::Get()).RecordRenderPass();
        RecordBarriers(list, incoming);
        RecordPass(m_Plan.Passes[index], list);
        RecordBarriers(list, m_Plan.Submissions.Batches[index].Releases, true);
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
            // Each placed image starts undefined after the alias memory dependency.
            const bool activate = !m_Activations.empty() && m_Activations[barrier.Resource.ID] &&
                                  barrier.SourceStages == RGStage::None;
            resolved.push_back({texture ? nullptr : m_Registry.GetBuffer(barrier.Resource),
                                texture ? m_Registry.GetTexture(barrier.Resource) : nullptr,
                                barrier.Before, barrier.After,
                                barrier.SourceStages, barrier.DestinationStages,
                                barrier.SourceQueue, barrier.DestinationQueue, release, barrier.Range.Offset, barrier.Range.Count, activate});
        }
        list->Barriers(resolved);
    }

    Vector<RHI::QueueToken> RenderGraph::ExecuteBatches(RHI::IGraphicsContext& context)
    {
        return ExecuteFrame(m_Plan, context, Execution::Offscreen, nullptr, nullptr).Tokens;
    }

    SubmissionReceipt RenderGraph::ExecuteFrame(RHI::IGraphicsContext& context, RenderStats* stats)
    {
        return ExecuteFrame(m_Plan, context, Execution::Frame, nullptr, stats);
    }

    SubmissionReceipt RenderGraph::ExecuteFrame(GraphPlanCache::RenderGraphInstance& instance,
        RHI::IGraphicsContext& context, Execution mode, RHI::ICommandList* borrowed, RenderStats* counters)
    {
        Timer timer;
        SubmissionReceipt receipt;
        const auto& batches = instance.Submissions.Batches;
        if (batches.size() != instance.Passes.size() || batches.size() != instance.Releases.size())
            throw std::logic_error("Compile before submitting batches");
        const bool presenting = mode == Execution::Frame && context.Drawable();
        const bool explicitQueues =
            std::ranges::any_of(instance.Passes, [](const auto& pass)
            {
                return pass.Queue != QueueKind::Graphics || std::ranges::any_of(pass.ExplicitUses, [](const RGUsage& use)
                {
                    return use.Stages == RGStage::Transfer || (use.Stages | RGStage::Compute) == use.Stages;
                });
            });
        const bool native = mode == Execution::Offscreen || !m_Imports.empty() || explicitQueues;
        if (mode == Execution::Borrowed && native)
            throw std::logic_error("Explicit queues and persistent imports require ExecuteFrame");
        auto& stats = counters ? *counters : (borrowed ? borrowed->Stats() : RenderStats::Get());
        stats.ResetGraphStats();
        if (!native)
        {
            Scope<RHI::ICommandList> primary;
            auto* cmdList = borrowed;
            if (mode == Execution::Frame)
            {
                primary = context.GetCommandBuffer();
                if (!primary)
                    throw std::runtime_error("Graphics context could not create a command list");
                cmdList = primary.get();
                cmdList->SetStats(stats);
                cmdList->Begin();
            }
            auto pins = Realize(context, true);
            if (cmdList)
                context.RetainRecording(*cmdList, std::move(pins));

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
                        parallel = context.RecordParallel(*cmdList, end - first,
                            [this, first](RHI::ICommandList& worker, size_t from, size_t to)
                            {
                                for (size_t i = first + from; i < first + to; ++i)
                                {
                                    RecordOne(i, &worker, m_Plan.Passes[i].Barriers);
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
                        RecordOne(first, cmdList, m_Plan.Passes[first].Barriers);
                    }
                    ReleaseTransientHandles(first);
                }
            }
            if (primary)
            {
                primary->End();
                receipt.RecordingMs = timer.ElapsedMillis();
                receipt.Tokens.resize(batches.size());
                const auto token = context.Submit(*primary);
                receipt.Accepted.Include(token);
                std::ranges::fill(receipt.Tokens, token);
            }
            return receipt;
        }

        ResourceHandoffs handoffs(context.Queues());
        for (const auto& [index, import] : m_Imports)
            if (import.Initial && instance.Resources.at(index).FirstPassIndex >= 0 &&
                (!import.Identity->Last || std::ranges::any_of(import.Identity->Boundaries,
                    [](const auto& boundary) { return !boundary.second.Last; })))
                handoffs.ValidateExternal(*import.Initial, instance.Resources[index], context);
        if (presenting)
            receipt.Accepted.Include(context.FlushFrameUploads());
        else if (!m_Imports.empty())
            context.FlushUploads();

        std::unordered_set<const RHI::ResourceHistory*> seen;
        for (const auto& [index, import] : m_Imports)
            if (instance.Resources.at(index).FirstPassIndex >= 0 && !seen.insert(import.Identity.get()).second)
                throw std::invalid_argument("Import each allocation once per graph");
        for (const auto& batch : batches)
        {
            for (const auto& use : batch.Uses)
            {
                const auto& node = instance.Resources.at(use.Resource.ID);
                if (node.Type == RGResourceType::Texture && node.TextureDesc.InitialState != RHI::ResourceState::Undefined)
                    throw std::invalid_argument("Fresh batch textures must start in Undefined state");
                if (node.Type != RGResourceType::ImportedTexture && node.Type != RGResourceType::ImportedBuffer)
                    continue;
                const auto import = m_Imports.find(use.Resource.ID);
                if (import == m_Imports.end())
                {
                    if (!presenting || node.ExternalTexture != context.Drawable() ||
                        use.State != RHI::ResourceState::RenderTarget || batch.PhysicalQueue != context.Queues().Graphics)
                        throw std::invalid_argument("Batch imports require shared ownership or the active drawable");
                    continue;
                }
            }
        }

        Vector<Vector<RGBarrier>> incoming(batches.size());
        Vector<Vector<QueueWait>> waits(batches.size());
        for (size_t i = 0; i < batches.size(); ++i)
        {
            for (const auto& barrier : instance.Passes[i].Barriers)
            {
                const auto import = m_Imports.find(barrier.Resource.ID);
                if (import == m_Imports.end() || barrier.SourceAccess != RGAccess::None)
                {
                    incoming[i].push_back(barrier);
                    continue;
                }
                const auto& [id, initial] = import->second;
                id->Visit(barrier.Range.Offset, barrier.Range.Count, [&](const auto& state, auto offset, auto count)
                {
                    if (const auto& pending = state.Released)
                    {
                        // The compiler partitions at every use boundary. A partial
                        // retry would encode an unmatched native ownership pair.
                        if (barrier.Range.Offset > pending->Offset ||
                            barrier.Range.Offset + barrier.Range.Count < pending->Offset + pending->Count)
                            throw std::logic_error("Retry the entire pending ownership range");
                        if (offset != pending->Offset)
                            return; // Already emitted at the start of this release.
                        count = pending->Count;
                    }
                    auto& patch = incoming[i].emplace_back(barrier);
                    patch.Range = {offset, count};
                    handoffs.Resolve(&state, initial, patch, waits[i]);
                });
            }
        }

        // Partition only after all pending acquisitions validate. This leaves
        // history unchanged on rejection and keeps accepted callbacks allocation-free.
        for (const auto& batch : batches)
        {
            for (const auto& use : batch.Uses)
            {
                const auto import = m_Imports.find(use.Resource.ID);
                if (import == m_Imports.end())
                    continue;
                const auto& node = instance.Resources.at(use.Resource.ID);
                auto& history = *import->second.Identity;
                history.Split(use.Range.Offset);
                const auto end = use.Range.Offset + use.Range.Count;
                if (end < node.BufferDesc.Size && node.Type == RGResourceType::ImportedBuffer)
                    history.Split(end);
            }
        }

        Vector<RHI::CommandBatch> commands;
        const auto prefix = handoffs.Sources.size();
        commands.reserve(prefix + batches.size());
        auto release = [this, &receipt](const Vector<RGBarrier>& barriers, RHI::QueueToken token)
        {
            receipt.Accepted.Include(token);
            for (const auto& barrier : barriers)
                if (auto it = m_Imports.find(barrier.Resource.ID); it != m_Imports.end())
                    it->second.Identity->Visit(barrier.Range.Offset, barrier.Range.Count, [&](auto& state, auto, auto)
                    {
                        state.Released = RHI::PendingAcquire{
                            {barrier.Before, barrier.SourceStages, barrier.SourceAccess, barrier.SourceQueue},
                            {barrier.After, barrier.DestinationStages, barrier.DestinationAccess, barrier.DestinationQueue},
                            token, barrier.Range.Offset, barrier.Range.Count};
                    });
        };
        for (const auto& source : handoffs.Sources)
        {
            commands.push_back({source.Queue, source.Physical, false, {},
                [this, &source](RHI::ICommandList& list) { RecordBarriers(&list, source.Releases, true); },
                [release, &source](RHI::QueueToken token) { release(source.Releases, token); }});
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
                [this, i, &incoming, &stats, &receipt](RHI::ICommandList& list)
                {
                    Timer recording;
                    list.SetStats(stats);
                    RecordOne(i, &list, incoming[i]);
                    ReleaseTransientHandles(i);
                    receipt.RecordingMs += recording.ElapsedMillis();
                },
                [this, &batch, release](RHI::QueueToken token)
                {
                    for (const auto& use : batch.Uses)
                        if (auto it = m_Imports.find(use.Resource.ID); it != m_Imports.end())
                            it->second.Identity->Visit(use.Range.Offset, use.Range.Count, [&](auto& state, auto, auto)
                            {
                                state.Publish({use.State, use.Stages, use.Access, batch.PhysicalQueue}, token);
                            });
                    release(batch.Releases, token);
                }});
        }

        // Ensure even a compute-only frame can transition the drawable and signal presentation.
        if (presenting && std::ranges::none_of(commands, [&](const auto& command)
            { return command.PhysicalQueue == context.Queues().Graphics; }))
        {
            commands.push_back({QueueKind::Graphics, context.Queues().Graphics, false, {},
                [](RHI::ICommandList&) {}, [&receipt](auto token) { receipt.Accepted.Include(token); }});
        }
        // Only an acquired frame has already drained its slot before realization.
        // A handoff or non-graphics pass could leave pooled storage on another queue.
        const bool pooled = presenting && !explicitQueues && prefix == 0 &&
            context.CompletedFrameSlot() == context.GetCurrentFrameIndex() &&
            std::ranges::all_of(commands, [graphics = context.Queues().Graphics](const auto& command)
            {
                return command.PhysicalQueue == graphics;
            });
        auto retained = Realize(context, pooled);
        receipt.RecordingMs = timer.ElapsedMillis();
        receipt.Tokens = context.Submit(commands, std::move(retained), presenting);
        receipt.Tokens.erase(receipt.Tokens.begin(), receipt.Tokens.begin() + prefix);
        receipt.Tokens.resize(batches.size());
        return receipt;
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

	auto RenderGraph::NextResourceHandle() -> RGResourceHandle
	{
        BeginDeclaration();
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
