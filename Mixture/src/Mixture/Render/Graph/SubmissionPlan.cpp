#include "mxpch.hpp"
#include "Mixture/Render/Graph/SubmissionPlan.hpp"
#include "Mixture/Render/Graph/ResourceHistory.hpp"
#include "Mixture/Render/Graph/RenderGraphDefinitions.hpp"
#include "Mixture/Render/RHI/Completion.hpp"

#include <algorithm>
#include <compare>
#include <optional>
#include <stdexcept>
#include <utility>

namespace Mixture
{
    void RGUsage::AppendKey(Vector<uint64_t>& key) const
    {
        key.insert(key.end(), {Resource.ID, static_cast<uint64_t>(Stages), static_cast<uint64_t>(Access),
                               static_cast<uint64_t>(State), Range.Offset, Range.Count, Producer});
    }

    uint32_t QueueMapping::Resolve(QueueKind queue) const
    {
        switch (queue)
        {
        case QueueKind::Graphics: return Graphics;
        case QueueKind::Compute: return Compute;
        case QueueKind::Transfer: return Transfer;
        }
        throw std::invalid_argument("Unknown logical queue");
    }

    namespace
    {
        using State = RHI::ResourceState;

        bool IsTexture(const RGResourceNode& node)
        {
            return node.Type == RGResourceType::Texture || node.Type == RGResourceType::ImportedTexture;
        }

        bool ValidUsage(const RGUsage& use, QueueKind queue, const RGResourceNode& node)
        {
            if (use.Stages == RGStage::None ||
                (use.Access != RGAccess::Read && use.Access != RGAccess::Write && use.Access != RGAccess::ReadWrite))
                return false;

            const bool texture = IsTexture(node);
            const auto usage = node.BufferDesc.Usage;
            // Every engine buffer accepts uploads. Storage buffers also permit readback copies.
            if (use.State == State::CopyDest)
                return use.Stages == RGStage::Transfer && use.Access == RGAccess::Write;
            if (use.State == State::CopySource)
                return use.Stages == RGStage::Transfer && use.Access == RGAccess::Read &&
                       (texture || usage == RHI::BufferUsage::TransferSrc || usage == RHI::BufferUsage::Storage);

            if (queue == QueueKind::Transfer)
                return false;

            if (use.Stages == RGStage::VertexInput)
                return !texture && queue == QueueKind::Graphics && use.Access == RGAccess::Read &&
                       ((use.State == State::VertexAndConstantBuffer && usage == RHI::BufferUsage::Vertex) ||
                        (use.State == State::IndexBuffer && usage == RHI::BufferUsage::Index));

            const auto allowed = queue == QueueKind::Compute ? RGStage::Compute :
                RGStage::Vertex | RGStage::Fragment | RGStage::Compute;
            if ((allowed | use.Stages) != allowed)
                return false;
            if (use.State == State::VertexAndConstantBuffer)
                return !texture && usage == RHI::BufferUsage::Uniform && use.Access == RGAccess::Read;
            return (texture || usage == RHI::BufferUsage::Storage) &&
                   (use.State == State::UnorderedAccess || (use.State == State::ShaderResource && use.Access == RGAccess::Read));
        }

        // Normalize legacy reads and writes once, before culling. A read-modify-write
        // operation has a single incoming transition, never an intra-pass barrier.
        Vector<RGUsage> DescribeUses(const RGPassNode& pass, const Vector<RGResourceNode>& resources)
        {
            auto resource = [&](RGResourceHandle handle) -> const RGResourceNode&
            {
                if (!handle.IsValid() || handle.ID >= resources.size())
                    throw std::out_of_range("Render pass refers to an unknown resource");
                return resources[handle.ID];
            };
            Vector<RGUsage> uses;
            const auto shader = pass.Queue == QueueKind::Compute ? RGStage::Compute : RGStage::Fragment;
            for (const auto& use : pass.ExplicitUses)
            {
                if (!ValidUsage(use, pass.Queue, resource(use.Resource)) ||
                    std::count(pass.Reads.begin(), pass.Reads.end(), use.Resource) != (use.Access != RGAccess::Write) ||
                    std::count(pass.BufferWrites.begin(), pass.BufferWrites.end(), use.Resource) != (use.Access != RGAccess::Read))
                    throw std::invalid_argument("Invalid or conflicting resource usage in pass " + pass.Name);
                uses.push_back(use);
            }
            auto find = [&](RGResourceHandle handle)
            {
                return std::find_if(uses.begin(), uses.end(), [&](const RGUsage& use) { return use.Resource == handle; });
            };
            for (auto handle : pass.Reads)
            {
                resource(handle);
                if (find(handle) != uses.end())
                    continue;
                if (pass.Queue == QueueKind::Transfer)
                    throw std::invalid_argument("Transfer reads require explicit copy usage in pass " + pass.Name);
                uses.push_back({handle, shader, RGAccess::Read, State::ShaderResource});
            }
            for (const auto& write : pass.Writes)
            {
                const auto& node = resource(write.Handle);
                if (!IsTexture(node) || pass.Queue != QueueKind::Graphics || find(write.Handle) != uses.end())
                    throw std::invalid_argument("Invalid or overlapping attachment in pass " + pass.Name);
                const bool depth = RHI::IsDepthFormat(node.TextureDesc.PixelFormat);
                uses.push_back({write.Handle, depth ? RGStage::DepthStencil : RGStage::ColorOutput,
                                write.LoadOp == RHI::LoadOp::Load ? RGAccess::ReadWrite : RGAccess::Write,
                                depth ? State::DepthStencilWrite : State::RenderTarget});
            }
            for (auto handle : pass.BufferWrites)
            {
                const auto& node = resource(handle);
                auto it = find(handle);
                if (it != uses.end() && it->Access != RGAccess::Read)
                    continue;
                if (IsTexture(node) || pass.Queue == QueueKind::Transfer)
                    throw std::invalid_argument("Invalid implicit storage write in pass " + pass.Name);
                if (it == uses.end())
                    uses.push_back({handle, shader, RGAccess::Write, State::UnorderedAccess});
                else
                    *it = {handle, shader, RGAccess::ReadWrite, State::UnorderedAccess};
            }
            return uses;
        }

        using Declarations = Vector<Vector<RGUsage>>;

        Declarations Lower(Vector<RGPassNode>& passes, const Vector<RGResourceNode>& resources)
        {
            Declarations declared;
            declared.reserve(passes.size());
            for (auto& pass : passes)
            {
                pass.RecordingIndex = declared.size();
                auto& uses = declared.emplace_back(DescribeUses(pass, resources));
                for (auto& use : uses)
                {
                    const auto& node = resources[use.Resource.ID];
                    const auto version = std::ranges::find_if(pass.Versions, [&](const auto& item)
                    {
                        return item.Version.Resource == use.Resource;
                    });
                    if (version != pass.Versions.end())
                    {
                        if (!version->Write && version->Version.Producer == SIZE_MAX)
                            throw std::invalid_argument("Missing producer in " + pass.Name + " for " + node.Name);
                        // DescribeUses merges repeated legacy accesses. Never let a
                        // narrower version silently replace a whole-resource use.
                        if (use.Access == RGAccess::ReadWrite ||
                            (!version->Write && std::ranges::count(pass.Reads, use.Resource) != 1) ||
                            (version->Write && std::ranges::count(pass.BufferWrites, use.Resource) > 1) ||
                            std::ranges::count_if(pass.Versions, [&](const auto& item)
                            {
                                return item.Version.Resource == use.Resource;
                            }) != 1)
                            throw std::invalid_argument("Conflicting versions in " + pass.Name + " for " + node.Name);
                        use.Range = version->Range;
                        use.Producer = version->Version.Producer;
                    }
                    // Native texture views currently expose only mip zero.
                    const uint64_t extent = IsTexture(node) ? 1 : node.BufferDesc.Size;
                    auto& range = use.Range;
                    if (range.Offset >= extent || !range.Count ||
                        (range.Count != UINT64_MAX && range.Count > extent - range.Offset))
                        throw std::invalid_argument("Invalid range in " + pass.Name + " for " + node.Name);
                    if (range.Count == UINT64_MAX)
                        range.Count = extent - range.Offset;
                    if (use.Access != RGAccess::Read)
                        use.Producer = pass.RecordingIndex;
                }
            }
            return declared;
        }

        // Split only at declared boundaries. A 4 GiB buffer with two adjacent
        // writes therefore needs two entries, independent of its byte size.
        struct Boundary
        {
            uint32_t Resource;
            uint64_t Offset;
            auto operator<=>(const Boundary&) const = default;
        };

        class Dependencies
        {
        public:
            explicit Dependencies(const Declarations& declared)
            {
                for (const auto& uses : declared)
                    for (const auto& use : uses)
                    {
                        m_Bounds.push_back({use.Resource.ID, use.Range.Offset});
                        m_Bounds.push_back({use.Resource.ID, use.Range.Offset + use.Range.Count});
                    }
                std::ranges::sort(m_Bounds);
                m_Bounds.erase(std::unique(m_Bounds.begin(), m_Bounds.end()), m_Bounds.end());
                m_State.resize(m_Bounds.size());
                m_Offsets.reserve(declared.size() + 1);
                m_Offsets.push_back(0);
            }

            void Cull(Vector<RGPassNode>& passes, const Vector<RGResourceNode>& resources,
                      const Declarations& declared)
            {
                Vector<bool> live(passes.size());
                for (size_t i = 0; i < passes.size(); ++i)
                {
                    const auto& pass = passes[i];
                    live[i] = pass.Root != RGRoot::None || pass.HasSideEffects ||
                              (pass.Writes.empty() && pass.BufferWrites.empty());
                    for (const auto& use : declared[i])
                    {
                        const auto& node = resources[use.Resource.ID];
                        const bool imported = node.Type == RGResourceType::ImportedBuffer ||
                                              node.Type == RGResourceType::ImportedTexture;
                        if (imported && use.Access != RGAccess::Read)
                            live[i] = true;
                        const bool exact = use.Access == RGAccess::Read && use.Producer != SIZE_MAX;
                        if (exact && use.Producer >= i)
                            throw std::invalid_argument("Dependency cycle in " + pass.Name + " for " + node.Name);
                        if (exact && !Produces(declared[use.Producer], use))
                            throw std::invalid_argument("Missing producer in " + pass.Name + " for " + node.Name);
                        Visit(use, [&](Segment& segment)
                        {
                            if (use.Access != RGAccess::Write)
                            {
                                const auto producer = exact ? use.Producer : segment.Writer;
                                if (producer == SIZE_MAX && !imported)
                                    throw std::invalid_argument("Missing producer in " + pass.Name + " for " + node.Name);
                                Link(producer);
                            }
                            if (use.Access != RGAccess::Read)
                                segment.Writer = i;
                        });
                    }
                    FinishPass();
                }
                // Every input targets an earlier declaration, so reverse order
                // visits all consumers before their producers, without recursion.
                for (size_t i = passes.size(); i-- > 0;)
                    if (live[i])
                        for (size_t edge = m_Offsets[i]; edge < m_Offsets[i + 1]; ++edge)
                            live[m_Edges[edge]] = true;

                size_t out = 0;
                for (size_t i = 0; i < passes.size(); ++i)
                    if (live[i])
                    {
                        if (out != i)
                            passes[out] = std::move(passes[i]);
                        ++out;
                    }
                passes.resize(out);
            }

            void Order(const Vector<RGPassNode>& passes, const Declarations& declared,
                       const Vector<RGResourceNode>& resources, SubmissionPlan& plan)
            {
                std::fill(m_State.begin(), m_State.end(), Segment{});
                m_Edges.clear();
                m_Offsets.resize(1);
                plan.Batches.clear();
                plan.Batches.resize(passes.size());
                // RAW, WAR and WAW edges all point forward in declaration
                // order. It is already the earliest-ready topological order.
                for (size_t i = 0; i < passes.size(); ++i)
                {
                    const auto& pass = passes[i];
                    for (const auto& use : declared[pass.RecordingIndex])
                        Visit(use, [&](Segment& segment)
                        {
                            if (use.Access == RGAccess::Read && use.Producer != SIZE_MAX &&
                                (segment.Writer == SIZE_MAX || passes[segment.Writer].RecordingIndex != use.Producer))
                                throw std::invalid_argument("Dependency cycle in " + pass.Name + " for " +
                                                            resources.at(use.Resource.ID).Name);
                            if (segment.Writer != i)
                                Link(segment.Writer);
                            if (use.Access == RGAccess::Read)
                            {
                                m_Readers.push_back({i, segment.Reader});
                                segment.Reader = m_Readers.size() - 1;
                                return;
                            }
                            for (auto r = segment.Reader; r != SIZE_MAX; r = m_Readers[r].Previous)
                                if (m_Readers[r].Pass != i)
                                    Link(m_Readers[r].Pass);
                            segment = {i, SIZE_MAX};
                        });
                    FinishPass();
                    plan.Batches[i].Predecessors.assign(m_Edges.begin() + m_Offsets[i], m_Edges.end());
                }
                plan.AdjacencyAllocations = m_Allocations;
            }

        private:
            struct Segment
            {
                size_t Writer = SIZE_MAX;
                size_t Reader = SIZE_MAX;
            };
            struct Reader
            {
                size_t Pass;
                size_t Previous;
            };

            static bool Produces(const Vector<RGUsage>& writes, const RGUsage& read)
            {
                return std::ranges::any_of(writes, [&](const auto& write)
                {
                    return write.Resource == read.Resource && write.Access != RGAccess::Read &&
                           write.Range.Offset <= read.Range.Offset &&
                           write.Range.Offset + write.Range.Count >= read.Range.Offset + read.Range.Count;
                });
            }

            void Visit(const RGUsage& use, auto visit)
            {
                const Boundary start{use.Resource.ID, use.Range.Offset};
                auto it = std::lower_bound(m_Bounds.begin(), m_Bounds.end(), start);
                for (; it->Offset < start.Offset + use.Range.Count; ++it)
                    visit(m_State[it - m_Bounds.begin()]);
            }

            void Link(size_t producer)
            {
                if (producer == SIZE_MAX)
                    return;
                if (m_Edges.size() == m_Edges.capacity())
                    ++m_Allocations;
                m_Edges.push_back(producer);
            }

            void FinishPass()
            {
                auto start = m_Edges.begin() + m_Offsets.back();
                std::sort(start, m_Edges.end());
                m_Edges.erase(std::unique(start, m_Edges.end()), m_Edges.end());
                m_Offsets.push_back(m_Edges.size());
            }

            Vector<Boundary> m_Bounds;
            Vector<Segment> m_State;
            Vector<Reader> m_Readers;
            Vector<size_t> m_Edges;
            Vector<size_t> m_Offsets;
            size_t m_Allocations = 0;
        };

        void AddHandoff(SubmissionBatch& consumer, SubmissionBatch& producer, size_t index, const RGBarrier& barrier)
        {
            // Ownership also changes on read-to-read transitions between exclusive queues.
            if (std::find(consumer.Predecessors.begin(), consumer.Predecessors.end(), index) == consumer.Predecessors.end())
                consumer.Predecessors.push_back(index);
            producer.Releases.push_back(barrier);
            for (auto& wait : consumer.Waits)
            {
                if (wait.Producer == index)
                {
                    wait.Stages = wait.Stages | barrier.DestinationStages;
                    return;
                }
            }
            consumer.Waits.push_back({index, barrier.DestinationStages});
        }

        void CompileBarriers(RGExecutionPlan& plan)
        {
            struct PreviousUse
            {
                std::optional<size_t> Batch;
                State Layout = State::Undefined;
                RGAccess Access = RGAccess::None;
                RGStage Stages = RGStage::None;
                std::optional<size_t> IncomingPass;
                size_t IncomingBarrier = 0;
            };
            struct Handoff
            {
                size_t Producer;
                size_t Consumer;
                size_t Barrier;
            };
            Vector<Handoff> handoffs;
            auto& batches = plan.Submissions.Batches;
            Vector<Boundary> bounds;
            for (const auto& batch : batches)
                for (const auto& use : batch.Uses)
                {
                    bounds.push_back({use.Resource.ID, use.Range.Offset});
                    bounds.push_back({use.Resource.ID, use.Range.Offset + use.Range.Count});
                }
            std::ranges::sort(bounds);
            bounds.erase(std::unique(bounds.begin(), bounds.end()), bounds.end());
            Vector<PreviousUse> history(bounds.size());
            for (size_t i = 0; i < bounds.size(); ++i)
            {
                const auto& node = plan.Resources[bounds[i].Resource];
                if (IsTexture(node))
                    history[i].Layout = node.TextureDesc.InitialState;
            }

            for (size_t i = 0; i < batches.size(); ++i)
            {
                auto& batch = batches[i];
                auto& barriers = plan.Passes[i].Barriers;
                barriers.clear();
                for (const auto& use : batch.Uses)
                {
                    auto start = std::lower_bound(bounds.begin(), bounds.end(), Boundary{use.Resource.ID, use.Range.Offset});
                    for (auto it = start; it->Offset < use.Range.Offset + use.Range.Count; ++it)
                    {
                        auto& prev = history[it - bounds.begin()];
                        const auto source = prev.Batch ? batches[*prev.Batch].PhysicalQueue : batch.PhysicalQueue;
                        const bool handoff = source != batch.PhysicalQueue;
                        const bool preparedDrawable = plan.Resources[use.Resource.ID].Type == RGResourceType::ImportedTexture &&
                                                      prev.Layout == State::RenderTarget;
                        if (!prev.Batch && prev.Layout == use.State &&
                            (preparedDrawable || (use.Access == RGAccess::Read && RHI::IsReadOnly(use.State))))
                        {
                            // The primary list transitions an acquired image before graph recording.
                            // Only skip the first use. Subsequent writes still need ordering.
                            prev = {i, use.State, use.Access, use.Stages, std::nullopt, 0};
                            continue;
                        }
                        // One dependency must cover every same-state reader on this queue.
                        // The next producer must also wait for all their stages.
                        if (!handoff && prev.Layout == use.State && prev.Access == RGAccess::Read && use.Access == RGAccess::Read)
                        {
                            prev.Stages = prev.Stages | use.Stages;
                            if (prev.IncomingPass)
                                plan.Passes[*prev.IncomingPass].Barriers[prev.IncomingBarrier].DestinationStages = prev.Stages;
                            prev.Batch = i;
                            continue;
                        }

                        if (handoff)
                            handoffs.push_back({*prev.Batch, i, barriers.size()});
                        barriers.push_back({use.Resource, prev.Layout, use.State, prev.Stages, use.Stages,
                                            prev.Access, use.Access, source, batch.PhysicalQueue,
                                            {it->Offset, (it + 1)->Offset - it->Offset}});
                        prev = {i, use.State, use.Access, use.Stages, i, barriers.size() - 1};
                    }
                }
            }
            // Materialize release pairs only after all reader masks are known.
            for (const auto& edge : handoffs)
            {
                AddHandoff(batches[edge.Consumer], batches[edge.Producer], edge.Producer,
                           plan.Passes[edge.Consumer].Barriers[edge.Barrier]);
            }
        }
    }

    void ResourceHandoffs::ValidateExternal(const RHI::ExternalState& initial, const RGResourceNode& node,
                                             const RHI::IGraphicsContext& context) const
    {
        const auto& state = initial.Access;
        if (state.Access == RGAccess::None)
        {
            if (state.Layout != State::Undefined || state.Stages != RGStage::None || initial.Submitted.Value)
                throw std::invalid_argument("Unowned allocations require host readiness and undefined layout");
            return;
        }
        if (initial.Submitted.Value && (initial.Submitted.Queue != state.Owner ||
            !context.GetDevice().HasSubmitted(initial.Submitted)))
            throw std::invalid_argument("External readiness requires a submitted token from the owner queue");

        // Aliased roles inherit the capabilities of the most capable physical queue.
        const auto queue = state.Owner == m_Queues.Graphics ? QueueKind::Graphics :
                           state.Owner == m_Queues.Compute ? QueueKind::Compute : QueueKind::Transfer;
        if (m_Queues.Resolve(queue) != state.Owner ||
            ((state.Stages | RGStage::Compute) == state.Stages && !context.SupportsCompute(state.Owner)))
            throw std::invalid_argument("Unsupported external resource owner or stage");

        const bool attachment = state.Layout == State::RenderTarget || state.Layout == State::DepthStencilWrite ||
                                state.Layout == State::DepthStencilRead;
        if (attachment)
        {
            const bool depth = state.Layout != State::RenderTarget;
            const bool validAccess = state.Layout == State::DepthStencilRead ? state.Access == RGAccess::Read :
                state.Access == RGAccess::Write || state.Access == RGAccess::ReadWrite;
            if (queue != QueueKind::Graphics || !IsTexture(node) || !validAccess ||
                depth != RHI::IsDepthFormat(node.TextureDesc.PixelFormat) ||
                state.Stages != (depth ? RGStage::DepthStencil : RGStage::ColorOutput))
                throw std::invalid_argument("Invalid external attachment access for " + node.Name);
            return;
        }

        // Apply the same access, shader-stage and allocation rules as explicit graph uses.
        if (!ValidUsage({node.Handle, state.Stages, state.Access, state.Layout}, queue, node))
            throw std::invalid_argument("Invalid external resource access for " + node.Name);
    }

    void RenderGraphAlgorithms::CullPasses(Vector<RGPassNode>& passes, const Vector<RGResourceNode>& resources)
    {
        const auto declared = Lower(passes, resources);
        Dependencies(declared).Cull(passes, resources, declared);
    }

    bool RenderGraphAlgorithms::SortPasses(Vector<RGPassNode>& passes, SubmissionPlan* submissions)
    {
        // The standalone ordering API has no descriptors. Legacy handles
        // therefore denote whole resources and need no descriptor validation.
        Declarations declared;
        for (auto& pass : passes)
        {
            pass.RecordingIndex = declared.size();
            auto& uses = declared.emplace_back();
            auto add = [&](RGResourceHandle handle, RGAccess access)
            {
                uses.push_back({handle, RGStage::None, access, State::Undefined});
            };
            for (auto handle : pass.Reads)
                add(handle, RGAccess::Read);
            for (const auto& write : pass.Writes)
                add(write.Handle, RGAccess::Write);
            for (auto handle : pass.BufferWrites)
                add(handle, RGAccess::Write);
        }
        SubmissionPlan scratch;
        Dependencies(declared).Order(passes, declared, {}, submissions ? *submissions : scratch);
        return true;
    }

    void RGExecutionPlan::Compile(QueueMapping queues)
    {
        Releases.clear();
        Submissions.Batches.clear();
        if (std::max({queues.Graphics, queues.Compute, queues.Transfer}) >= RHI::CompletionSet::Capacity)
            throw std::invalid_argument("Physical queue index exceeds completion capacity");

        for (const auto& pass : Passes)
            queues.Resolve(pass.Queue);
        auto declared = Lower(Passes, Resources);
        Dependencies dependencies(declared);
        dependencies.Cull(Passes, Resources, declared);
        dependencies.Order(Passes, declared, Resources, Submissions);
        RenderGraphAlgorithms::CalculateResourceLifetimes(Passes, Resources);
        for (size_t i = 0; i < Passes.size(); ++i)
        {
            auto& batch = Submissions.Batches[i];
            batch.PhysicalQueue = queues.Resolve(Passes[i].Queue);
            batch.Uses = std::move(declared[Passes[i].RecordingIndex]);
        }
        CompileBarriers(*this);
        Releases.resize(Passes.size());
        for (const auto& node : Resources)
        {
            const bool transient = node.Type == RGResourceType::Texture || node.Type == RGResourceType::Buffer;
            if (transient && node.LastPassIndex >= 0)
                Releases[static_cast<size_t>(node.LastPassIndex)].push_back(node.Handle);
        }
    }
}
