# C# play scripts

Install the .NET 10 SDK and regenerate the Premake projects. Tests and Editor build the host with the SDK's Roslyn compiler. Keep the Managed folder with the build. The editor accepts a registered UTF-8 `.cs` source under Assets/Script (type 7, maximum 64 KiB). Existing scripts in other languages need a manual port. Keep UUIDs and scene properties when replacing their sidecars.

```csharp
public sealed class Player : Script
{
    public override (float X, float Y, bool Click) Update(
        float dt, float x, float y, bool trigger, float speed)
        => (dt * x * speed, dt * y * speed, trigger);
}
```

Define Player outside a namespace with a public parameterless constructor. Optional overrides `public override void Create()` and `public override void Destroy()` handle session state. Update returns relative movement and a click request. The engine checks entity generation and rejects nonfinite or out-of-bounds movement.

Opening a scene grants no execution permission. Validation compiles in memory and checks the class contract without loading the resulting assembly. Grant trust under File for one Play only. **C# can access files, processes and the network with your permissions.** This is full-trust code with no memory sandbox.

Each player has a separate child process. Reload starts and initializes a candidate before replacing the active player. Failed compilation or initialization leaves the current player active. The engine exchanges invariant-culture values synchronously over standard streams. The Script Editor and play loop compile in the background. Play keeps at most one candidate per entity. Only the owner thread authorizes initialization after checking the latest revision and entity generation. Editing the buffer or reopening a source invalidates pending saves. Offline callers can wait for compilation. Shutdown joins outstanding work. Response deadlines are 15 seconds for compilation, 1.5 seconds for activation, one second per update and half a second for shutdown. A stuck worker can be terminated without completing Destroy. Use this implementation for small scenes.

Before Create, the host sets `EntityId` (unsigned 64-bit UUID), `Position` (X, Y, Z) and the saved float parameters. Read a case-sensitive value with `Parameter("boost", 1f)`. The second argument is the fallback. Position refreshes before each Update. Parameters refresh when the script is started or reloaded. No native entity pointer crosses the process boundary.
