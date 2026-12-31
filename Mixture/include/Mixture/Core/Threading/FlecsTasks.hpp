#pragma once

namespace flecs
{
    struct world;
}

namespace Mixture
{
    class FlecsTasks
    {
    public:
        /** Install process-lifetime hooks on the application thread before creating worlds.
         *  An already locked foreign OS API leaves engine progression serial.
         */
        static void Install();

        /** Synchronously advance a borrowed world on its owner thread. Calls across worlds
         *  serialize. Systems must not throw or recursively progress another world.
         *  Falls back to serial execution without a guaranteed worker.
         */
        static void Progress(flecs::world& world, float deltaTime);
    };
}
