#pragma once

#include <functional>
#include <memory>

namespace Mixture
{
    /** Serial asset work. Implementations must reject submissions after shutdown
     * begins and finish all accepted jobs before Shutdown returns. */
    class IAssetExecutor
    {
    public:
        using Job = std::function<void()>;
        virtual ~IAssetExecutor() = default;
        virtual bool Submit(Job job) = 0;
        virtual void WaitForIdle() = 0;
        virtual void Shutdown() = 0;

        static std::unique_ptr<IAssetExecutor> Create();
    };
}
