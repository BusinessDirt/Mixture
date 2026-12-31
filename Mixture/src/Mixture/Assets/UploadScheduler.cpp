#include "mxpch.hpp"
#include "Mixture/Assets/UploadScheduler.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace Mixture
{
    void UploadScheduler::SetBackend(std::function<bool()> available, std::function<RHI::QueueToken()> submit,
                                     std::function<bool(const RHI::CompletionSet&)> complete)
    {
        if (!m_InFlight.empty() || !m_Queued.empty() || !available || !submit || !complete)
            throw std::logic_error("Upload backend requires an idle scheduler and valid callbacks");
        m_Available = std::move(available);
        m_Submit = std::move(submit);
        m_Complete = std::move(complete);
    }

    std::shared_ptr<UploadScheduler::Result> UploadScheduler::Enqueue(size_t bytes, std::function<Commit()> prepare)
    {
        auto ticket = std::make_shared<Result>();
        m_Queued.push_back({bytes, std::move(prepare), ticket});
        return ticket;
    }

    UploadReport UploadScheduler::Pump(UploadBudget budget)
    {
        UploadReport report;
        size_t dedicated = 0;
        for (auto it = m_InFlight.begin(); it != m_InFlight.end();)
        {
            if (m_Complete(it->Uses))
            {
                for (auto& result : it->Results)
                    result->Ready = true;
                it = m_InFlight.erase(it);
            }
            else
            {
                report.Outstanding += it->Bytes;
                dedicated += it->Dedicated;
                ++it;
            }
        }

        std::erase_if(m_Queued, [](const Job& job) { return job.Ticket.expired(); });
        if (m_Queued.empty() || !budget.Submissions || (m_Available && !m_Available()))
        {
            report.Deferred = m_Queued.size();
            return report;
        }

        // Allocate tracking before the first backend copy can be accepted.
        auto& batch = m_InFlight.emplace_back();
        const auto count = std::min(budget.Candidates, m_Queued.size());
        batch.Results.reserve(count);
        const auto charge = [&](size_t bytes)
        {
            report.Bytes += bytes;
            report.Outstanding += bytes;
            if (bytes > UploadBudget::Ring)
            {
                dedicated += bytes;
                batch.Dedicated += bytes;
            }
        };
        const auto start = std::chrono::steady_clock::now();
        for (size_t i = 0; i < count && std::chrono::steady_clock::now() - start < budget.Preparation; ++i)
        {
            auto& job = m_Queued.front();
            auto result = job.Ticket.lock();
            const size_t spill = job.Bytes > UploadBudget::Ring ? job.Bytes : 0;
            if (!result)
            {
                m_Queued.pop_front();
                continue;
            }
            if (job.Bytes > budget.Bytes || job.Bytes > budget.Outstanding || spill > budget.Dedicated)
            {
                OPAL_WARN("AssetManager", "Upload of {} bytes exceeds whole-asset budget", job.Bytes);
                ++report.Rejected;
                result->Ready = true;
                m_Queued.pop_front();
                continue;
            }
            if (job.Bytes > budget.Bytes - report.Bytes ||
                report.Outstanding > budget.Outstanding - job.Bytes || dedicated > budget.Dedicated - spill)
                break;
            auto work = std::move(job);
            m_Queued.pop_front();
            batch.Results.push_back(result);
            try
            {
                result->CommitReady = work.Prepare();
            }
            catch (const RHI::UploadBusy& busy)
            {
                // Only a staged prefix needs submission. Keep earlier jobs intact.
                charge(std::min(work.Bytes, busy.StagedBytes));
                batch.Results.pop_back();
                m_Queued.push_front(std::move(work));
                break;
            }
            catch (const std::exception& error)
            {
                OPAL_ERROR("AssetManager", "Upload preparation failed: {}", error.what());
            }
            catch (...)
            {
                OPAL_ERROR("AssetManager", "Unknown upload preparation failure");
            }
            // Other failures may have recorded copies without reporting their size.
            charge(work.Bytes);
            if (!result->CommitReady)
                ++report.Rejected;
        }
        report.Deferred = m_Queued.size();
        batch.Bytes = report.Bytes;
        if ((batch.Bytes || !batch.Results.empty()) && m_Submit)
        {
            try
            {
                batch.Uses.Include(m_Submit());
                ++report.Submissions;
            }
            catch (...)
            {
                OPAL_ERROR("AssetManager", "Upload batch submission failed");
                for (auto& result : batch.Results)
                {
                    report.Rejected += bool(result->CommitReady);
                    result->CommitReady = {};
                }
            }
        }
        if (batch.Uses.Empty())
        {
            for (auto& result : batch.Results)
                result->Ready = true;
            report.Outstanding -= batch.Bytes;
            m_InFlight.pop_back();
        }
        return report;
    }
}
