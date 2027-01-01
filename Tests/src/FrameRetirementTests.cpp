#include "Mixture/Core/FrameCoordinator.hpp"
#include "Mixture/Render/RHI/ICommandList.hpp"
#include <gtest/gtest.h>
#include <array>
#include <memory>
#include <stdexcept>

namespace Mixture::Tests
{
	namespace
	{
		class PartialSubmission final : public RHI::IGraphicsContext
		{
		public:
			RHI::CompletionFrontier Completion;
			RHI::CompletionSet Pending;
			unsigned Resets = 0, Releases = 0;

			RHI::GraphicsAPI GetAPI() const override
			{
				return RHI::GraphicsAPI::None;
			}

			RHI::IGraphicsDevice& GetDevice() const override
			{
				throw std::logic_error("No device");
			}

			void OnResize(uint32_t, uint32_t) override {}

			uint32_t GetSwapchainWidth() const override
			{
				return 0;
			}

			uint32_t GetSwapchainHeight() const override
			{
				return 0;
			}

			uint32_t GetCurrentFrameIndex() const override
			{
				return 0;
			}

			bool SlotReady() override
			{
				return Completion.IsComplete(Pending);
			}

			void PrepareSlot() override
			{
				++Resets;
			}

			RHI::ITexture* AcquireImage() override
			{
				return nullptr;
			}

			Scope<RHI::ICommandList> CreateList() override
			{
				return {};
			}

			RHI::QueueToken SubmitList(bool) override
			{
				return {};
			}

			void PresentImage() override {}

			void ReleaseFrame(bool) noexcept override
			{
				++Releases;
			}

			QueueMapping Queues() const override
			{
				return {0, 0, 1};
			}

			RHI::QueueToken SubmitBatch(std::span<const RHI::CommandBatch> batches, std::span<const RHI::QueueToken> accepted) override
			{
				auto token = Completion.Submit(batches[accepted.size()].PhysicalQueue, [&](auto)
											   {
if(accepted.size()==2)throw std::runtime_error("Rejected third submission"); });
				Pending.Include(token);
				return token;
			}
		};
	} // namespace

	TEST(FrameRetirementTests, PartialSubmitRetainsSlot)
	{
		for (uint32_t first : {0u, 1u})
		{
			PartialSubmission context;
			FrameCoordinator coordinator(context);
			auto pin = std::make_shared<int>(42);
			std::weak_ptr<int> observer = pin;
			std::array<RHI::CommandBatch, 3> batches{};
			unsigned accepted = 0;
			for (auto& batch : batches)
			{
				batch.Record = [](auto&) {};
				batch.Accepted = [&](auto)
				{ ++accepted; };
			}
			batches[1].Kind = QueueKind::Transfer;
			batches[1].PhysicalQueue = 1;
			EXPECT_THROW(context.Submit(batches, {std::move(pin)}), std::runtime_error);
			ASSERT_EQ(accepted, 2u);
			EXPECT_FALSE(context.Completion.HasSubmitted({0, 2}));
			EXPECT_EQ(context.Releases, 1u);
			context.Completion.Signal({first, 1});
			EXPECT_FALSE(coordinator.TryAdmit());
			EXPECT_EQ(context.Resets, 1u);
			EXPECT_FALSE(observer.expired());
			context.Completion.Signal({1 - first, 1});
			auto slot = coordinator.TryAdmit();
			ASSERT_TRUE(slot);
			EXPECT_TRUE(observer.expired());
			EXPECT_EQ(context.Resets, 2u);
			slot.reset();
			EXPECT_EQ(context.Releases, 2u);
		}
	}
} // namespace Mixture::Tests
