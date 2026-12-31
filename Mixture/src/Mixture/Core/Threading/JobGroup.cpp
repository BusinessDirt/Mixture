#include "mxpch.hpp"
#include "Mixture/Core/Threading/JobGroup.hpp"

namespace Mixture::Detail
{
    void JobGroup::Attach(const Ref<JobGroup>& child, std::span<const JobToken> parents)
    {
        size_t linked = 0;
        try
        {
            for (const auto& token : parents)
            {
                const auto& parent = token.m_Group;
                if (parent && parent->Result.Status == JobStatus::Pending)
                {
                    parent->Children.push_back(child);
                    ++child->Remaining;
                }
                else if (!parent || parent->Result.Status != JobStatus::Completed)
                    child->Cancelled = true;
                ++linked;
            }
        }
        catch (...)
        {
            // Roll back every appended edge, including duplicate parent tokens.
            for (const auto& token : parents.first(linked))
                if (token.m_Group && token.m_Group->Result.Status == JobStatus::Pending)
                    token.m_Group->Children.pop_back();
            throw;
        }
    }

    void JobGroup::Run()
    {
        if (!Cancelled)
        {
            try
            {
                Callback();
            }
            catch (...)
            {
                Result.Error = std::current_exception();
            }
        }
        // Release captures outside the scheduler lock, before publishing completion.
        Callback = {};
    }
} // namespace Mixture::Detail
