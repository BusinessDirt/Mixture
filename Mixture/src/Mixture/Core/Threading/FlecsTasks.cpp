#include "mxpch.hpp"
#include "Mixture/Core/Threading/FlecsTasks.hpp"
#include "Mixture/Core/Threading/TaskSystem.hpp"

#include <atomic>
#include <flecs.h>
#include <latch>
#include <mutex>

namespace Mixture
{
    namespace
    {
        std::atomic_flag s_Progressing;
        ecs_os_api_task_new_t s_DefaultNew;
        ecs_os_api_task_join_t s_DefaultJoin;

        struct ProgressGuard
        {
            ProgressGuard()
            {
                while (s_Progressing.test_and_set())
                    s_Progressing.wait(true);
            }

            ~ProgressGuard()
            {
                s_Progressing.clear();
                s_Progressing.notify_one();
            }
        };

        struct Participant
        {
            JobToken Token;
            std::latch Ready{1};
            ecs_os_thread_callback_t Callback = nullptr;
            void* Stage = nullptr;
            void* Result = nullptr;

            void Run()
            {
                Ready.wait();
                if (Callback)
                    Result = Callback(Stage);
            }
        };

        thread_local Participant* s_Current = nullptr;

        auto Start(ecs_os_thread_callback_t callback, void* stage) -> ecs_os_thread_t
        {
            if (!s_Current || stage != s_Current->Stage || s_Current->Callback)
                return s_DefaultNew(callback, stage);

            s_Current->Callback = callback;
            s_Current->Ready.count_down();
            return reinterpret_cast<ecs_os_thread_t>(s_Current);
        }

        auto Join(ecs_os_thread_t task) -> void*
        {
            if (!s_Current || task != reinterpret_cast<ecs_os_thread_t>(s_Current))
                return s_DefaultJoin(task);

            TaskSystem::Join(s_Current->Token);
            return s_Current->Result;
        }
    }

    void FlecsTasks::Install()
    {
        static std::once_flag installed;
        std::call_once(installed, []
        {
            ecs_os_set_api_defaults();
            auto api = ecs_os_get_api();
            s_DefaultNew = api.task_new_;
            s_DefaultJoin = api.task_join_;
            api.task_new_ = Start;
            api.task_join_ = Join;
            ecs_os_set_api(&api);
        });
    }

    void FlecsTasks::Progress(flecs::world& world, float deltaTime)
    {
        ProgressGuard guard;
        Participant worker;
        if (ecs_os_api.task_new_ != Start ||
            !TaskSystem::TryReserveWorker([&worker] { worker.Run(); }, worker.Token))
        {
            ecs_set_task_threads(world.c_ptr(), 1);
            world.progress(deltaTime);
            return;
        }

        ecs_set_task_threads(world.c_ptr(), 2);
        worker.Stage = ecs_get_stage(world.c_ptr(), 1);
        s_Current = &worker;
        world.progress(deltaTime);
        s_Current = nullptr;

        // Release an unused reservation if Flecs skipped task creation.
        if (!worker.Callback)
            worker.Ready.count_down();
        TaskSystem::Join(worker.Token);
    }
}
