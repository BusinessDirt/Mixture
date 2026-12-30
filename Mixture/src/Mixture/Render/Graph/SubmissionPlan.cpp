#include "mxpch.hpp"
#include "Mixture/Render/Graph/SubmissionPlan.hpp"
#include "Mixture/Render/Graph/ResourceHistory.hpp"
#include "Mixture/Render/Graph/RenderGraphDefinitions.hpp"
#include "Mixture/Render/RHI/Completion.hpp"

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <utility>

namespace Mixture
{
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
            Vector<PreviousUse> history(plan.Resources.size());
            for (size_t i = 0; i < plan.Resources.size(); ++i)
                if (IsTexture(plan.Resources[i]))
                    history[i].Layout = plan.Resources[i].TextureDesc.InitialState;

            for (size_t i = 0; i < batches.size(); ++i)
            {
                auto& batch = batches[i];
                auto& barriers = plan.Passes[i].Barriers;
                barriers.clear();
                for (const auto& use : batch.Uses)
                {
                    auto& prev = history[use.Resource.ID];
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
                                        prev.Access, use.Access, source, batch.PhysicalQueue});
                    prev = {i, use.State, use.Access, use.Stages, i, barriers.size() - 1};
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

    void RGExecutionPlan::Compile(QueueMapping queues)
    {
        Releases.clear();
        Submissions.Batches.clear();
        if (std::max({queues.Graphics, queues.Compute, queues.Transfer}) >= RHI::CompletionSet::Capacity)
            throw std::invalid_argument("Physical queue index exceeds completion capacity");

        Vector<Vector<RGUsage>> declared;
        declared.reserve(Passes.size());
        for (auto& pass : Passes)
        {
            queues.Resolve(pass.Queue);
            pass.RecordingIndex = declared.size();
            declared.push_back(DescribeUses(pass, Resources));
        }
        RenderGraphAlgorithms::CullPasses(Passes, Resources);
        if (!RenderGraphAlgorithms::SortPasses(Passes, &Submissions))
            throw std::logic_error("Cannot order render passes");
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
