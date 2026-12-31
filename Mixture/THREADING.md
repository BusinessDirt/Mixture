# Thread ownership

The application thread owns window polling, event delivery, the layer stack,
scene mutation, UI, render graph orchestration and GPU submission. Event delivery
uses the attachment order at dispatch start. Removed layers lose their turn.
A newly attached layer starts receiving events on the next dispatch. Keep
the currently executing layer alive until its callback returns. Change the
stack outside update and render traversal.

## CPU dependency groups

The application thread starts and stops TaskSystem. Shutdown closes admission,
drains accepted work and joins workers. Submit owned callbacks from any thread.
Keep borrowed data alive through Join, including on cancellation. A rejected
submission owns no work and does not wait for its inputs. Join accepted inputs
individually if submission of their final group fails. Legacy Submit and
SubmitFuture throw on rejection.

Declare dependencies at submission. A job runs only after all parents succeed.
Failure or rejection cancels dependent callbacks after their other parents settle.
Worker joins can run only the target and its unfinished prerequisites. Keep
waits acyclic, release locks before joining and use token joins for nested work.
External callers wait without running callbacks. QueueDelay starts at readiness
and JoinTime includes work performed while waiting.

The initial limits are 1024 outstanding jobs plus 64 reserved critical slots.
At most half the workers (at least one) pick up ordinary background work.
A worker joining a prerequisite lends its lane to that work even when the
background limit is full, so the limit cannot stall its own wait chain. Background
jobs waiting 16 ms take precedence on eligible lanes. These are starting
values pending workload measurements.

## Frame admission

On the application thread, call `FrameCoordinator::TryAdmit()` before sampling
input. A busy slot returns empty without resetting storage. `WaitForSlot`
pumps events between probes and cancels when the pump returns false. A lost
device throws and requires context teardown. Keep the context alive until
all slot and frame leases are gone.

An offscreen list or batch consumes the current reservation. After publication
and simulation, check the contained `SlotLease` itself, since its optional can
remain engaged after consumption. Reserve again if needed, then call
`Acquire(std::move(*slot))`. A skipped drawable releases this reservation.
Every accepted queue use still protects its storage, including submissions
without presentation. The legacy no-argument `Acquire()` waits for a slot
without pumping events.

## Migrating frame callers

The graphics context frame API has a source-breaking change. Replace
`BeginFrame()` with `Acquire()`. For direct rendering, use `frame->Image()`
as the borrowed backbuffer. For a render graph, import the lease itself so
the graph knows the backend already handles the initial image transition.
Replace `EndFrame()` with explicit submission and presentation while the
command list is still alive.

```cpp
graph.Clear();
if (auto frame = context.Acquire())
{
    graph.ImportResource("SwapchainBackbuffer", *frame);
    // Add passes targeting SwapchainBackbuffer here.
    graph.Compile();
    auto commands = context.GetCommandBuffer();
    if (!commands)
        throw std::runtime_error("Graphics context could not create a command list");
    commands->Begin();
    graph.Execute(commands.get(), &context);
    commands->End();
    context.Submit(*commands);
    context.Present(std::move(*frame));
}
```

Skip the frame when acquisition returns empty. Dropping the lease abandons
presentation and invalidates the associated list. For offscreen work, omit
acquisition and presentation and still call `Submit`. Keep the context alive
until both the lease and the list are destroyed. ImGui's own frame methods
are unchanged.

## Recording ownership

After compiling with the context's queue mapping, call `ExecuteFrame` on the
application thread and present the same lease on success. A submission receipt
contains pass tokens in graph order and the highest accepted value per physical
queue. Graphics passes on one primary list share a token. The legacy `Execute`
borrows a primary list and `ExecuteBatches` submits offscreen.

Persistent imports use shared ownership. Each byte interval tracks its writer,
readers and accepted ownership release. After a rejected acquire, retry the complete released range
on the same destination queue and layout. The source signals after its accepted release
without repeating that release. History publication happens after each accepted
batch, and the slot pins resources through completion even on partial failure.

Graphics frame recording defaults to serial. With `SetParallelRecording(true)`,
the application thread freezes the registry, resolves resources and groups
contiguous independent passes marked `AllowParallelRecording()`. Only these
callbacks may run on the task pool. Capture immutable data, pin GPU resources,
declare all accesses, use the supplied list and its counters, and never submit
work, wait on sibling tasks, mutate the graph or access UI from a callback.
Each pass binds its own state. The application thread joins all jobs before
appending their results in graph order and releasing logical handles. Worker
failure invalidates the unsubmitted list and drops recording pins after the
join. Native command storage remains slot-owned until completion. Legacy passes
and explicit offscreen multi-queue batches continue to record serially.

The watcher forwards filesystem changes to the bounded I/O queue. At root
setup the application waits for the reader to index existing sidecars under
the shared metadata lock. Tickets consult the in-memory catalog. Legacy
GetAsset can still perform synchronous discovery on a miss.

The reader reserves input bytes before chunked reads and scratch and pending
capacity before transferring owned data to TaskSystem. Zero priority uses
background work. Standalone tools without a scheduler decode inline on the
reader. Scratch charges estimate private decoder allocations. Slang compilation
reserves 64 MiB scratch and 16 MiB output, rejecting oversized results.
Cancellation detaches demand-only work at collection. Active consumers keep
their charges until they release the bytes. No worker calls layers or a graphics
device. The application pumps reload notifications after window events and
before updates. Removing a subscription also skips queued deliveries that
have not yet started. Callbacks run outside the registry lock and may remove
themselves.

Shutdown waits for GPU work before detaching layers. A consumer must remove
its subscriptions on detach. The asset manager stops the watcher, cancels
requests, drains the reader and scheduled decodes, then discards undelivered notifications. It never
calls a detached renderer during teardown. Bind one root or resolver on
the application thread after startup. Switching requires Shutdown and Init to
drain the watcher, reads and decodes and clear the old UUID index and cache.

Workers decode version 1 mesh and material fixtures into owned CPU data.
The mesh format contains exactly three position/normal/UV vertices and three
indices. Material references are unresolved UUIDs for a required shader and
an optional texture. A valid record alone does not establish binding compatibility.
Save material overrides only on the owning thread.

Decoded assets enter a byte-limited queue. The application calls
`PublishReady` before acquiring a drawable. It dispatches notifications
after commit for up to 500 µs by default. A callback can finish after that
window. Undelivered subscribers stay queued and are rechecked on dispatch.
Legacy `PublishPending` leaves notifications for `DispatchReloadCallbacks`. The default limit is eight
candidates per frame. `WaitForIdle` also publishes ready candidates and is for
the application thread. Configure upload handlers on that thread outside a
publish call. Preparation may fail or be superseded. After physical completion
the uploader hook finalizes private candidate data outside the cache lock.
The hook must not throw, publish independently or reenter publication.
The engine still prepares native shader and pipeline replacements and checks
currency before installing the group. Only a successful swap emits a generation
diagnostic.
A failed candidate leaves the previous resident asset intact. Hot reload keeps
the handle valid. Resolve it again to access the replacement. Existing shared references
remain usable after eviction. PinResident returns the record generation and
content revision alongside the strong reference. A replacement preserves
generation. Reacquisition after eviction creates a fresh record. Each admitted
read has a unique sequence even when replacing an outstanding request.

MemoryUsage::Committed counts cached CPU payloads, texture and mesh GPU
payloads, native upload reservations and retiring allocations. GPU bytes
are logical resource sizes. Driver overhead, pipeline caches and staging
arenas are separate. Pending CPU payloads, compressed input, decoder output
reservations and scratch each have separate counters. A submitted cancellation
keeps its charge until the upload result is released. Even after release a
Vulkan transfer slot may own the native destination independently of the
wrapper. Retiring bytes fall when those owners and frame pins expire.

Admission favors unrequested assets and then lower priorities, with LRU
tie breaking and one boundary of protection after publication. Waiting
candidates gain one effective priority level every 120 boundaries. Pinned
revisions and active reloads are protected. If no room remains the candidate
stays pending and publication reports pressure. WaitForIdle returns in that
case. Release pins or raise capacity before retrying. Explicitly shrinking
the cache can evict live records immediately. Borrowers keep their charges
even if that temporarily exceeds the reduced limit.

## Flecs progression

Application and standalone scenes install the process-wide Flecs OS hooks before
creating worlds. Flecs locks its OS API once, so hooks stay installed through
the final world destructor. Tasks outside the reserved stage use the original
OS callbacks. Layer shutdown releases scene worlds before scheduler shutdown.

Only world owners call Progress, never scheduler jobs or systems. A process-wide
gate serializes updates. Initially use two participants, the owner and one
reserved worker. Count all outstanding jobs against worker availability and
run serially on a single worker, saturation or stopped admission. Configure
stages before progression. Flecs runs staged systems and owns merges. Systems
must not throw, recursively progress worlds or wait on another world update.

### Fixed simulation and presentation

The application thread pumps events and publishes assets, then runs every
layer's frame boundary before any fixed update. The editor drains queued UI
edits here, even on paused or zero-tick frames. Scene replacement cancels
pending edits. Keyboard transitions remain pending until every layer has
seen the same tick input. Held keys persist across ticks.

Only fixed updates progress Flecs. Each scene captures transforms before
progression using generation-bearing entity IDs. Use Scene::Teleport for
discontinuous edits between ticks. After progression the editor freezes an
owned view with interpolated transforms and the current primary camera look.
Real-time updates and ImGui continue when simulation pauses. Rendering uses
the frozen view even if the next simulation tick is several frames away.

### Frame storage and timing

The last fixed layer returns after Flecs merge. Only then can EndTick clear
edge scratch. Recording jobs borrow lane counters and graph declarations.
The application joins every accepted job before rethrowing a failure or
releasing the stack arrays. Graph declarations have a 64 KiB primary arena
and one lazy 8 KiB spill block. The frame scope clears them on return or
unwind. Keep GPU references in graph Retain calls so Execute transfers pins
to the context before this clear. Only admission of a retired slot releases
submitted pins and permits backend pool and descriptor reuse.

Editor benchmark MIX_RUNTIME rows report milliseconds for slot wait,
drawable acquisition, longest ready queue delay, summed worker joins,
publication including callbacks and first input callback to present return
(-1 when absent). That last sample is a proxy for display latency. The last
four columns are worker scratch and declaration high-water bytes followed
by lifetime spill and exhaustion counts. RAM and VRAM sample once per second.

## Residency demand

Any thread may request a catalog UUID, adjust priority, cancel or poll a ticket.
Keep the ticket alive to maintain demand after publication. Release is idempotent.
Admission errors are immediate. The application thread collects providers and
ticket changes in PublishPending or WaitForIdle and resolves accepted tickets
once there or at shutdown. A failed demand can be retried with a new ticket.
The last collected desired details and priority are independent of the cache.
QueryResidency pins the active revision even if demand later drops.

Register and reset provider subscriptions on the application thread before
destroying captured state. Providers run without service locks and return owned
demand values. The editor reads enabled mesh paths and primary camera distance
at this boundary. Partial detail is unsupported unless the caller explicitly
accepts a whole-asset fallback.

## Material activation

At publication the application thread expands the collected roots through
decoded and active UUID edges. Required references gate activation. Optional
textures start with an immutable white texel and can be replaced at a later
boundary. Streaming edges contribute demand without gating and build-only
references never enter the runtime graph. A legacy load supplies demand while
its candidate waits. Independent tickets retain shared children until release.

Material bindings belong to the application thread. Copy Bindings() to retain
a shader and texture across reload. The application validates every affected
surface before invoking shader and pipeline preparation. Failed preparation
discards the candidate. A successful commit replaces resource bindings while
retaining edited parameters, then queues notifications outside the cache lock.
Extraction pins a conventional sampled page for each resolved runtime texture
unless the material already supplies an explicit page. Multiple draws can share
that frozen page. A subsequent reload only affects later extractions.

## Upload publication

ConfigureUploads borrows the live context through AssetManager shutdown. At
the application boundary before drawable acquisition, PublishReady polls
accepted queue tokens, admits work without waiting for a slot, and submits
at most one batch. The default limits are eight candidates, a 2 ms preparation
window, 16 MiB per batch and 32 MiB outstanding. A rotating cursor limits
admission inspections to the candidate count, including blocked entries.
Admission and upload preparation receive up to a quarter and half of the
window respectively. Ready publication receives at least a quarter and
can use remaining time. Preparation is
non-preemptive. A whole asset exceeding the byte limits is rejected. A busy
slot, ring or spill allocation postpones work. WaitForIdle is an explicit
application-thread drain for setup and tests. A live drawable or command
list causes a logic error. Release it before retrying. A failed Vulkan upload
submission requires context teardown and cannot be replayed on a later frame.

Vulkan retains staging and native destinations through transfer completion.
A 4 MiB aligned ring handles ordinary copies. Dedicated spills share a
16 MiB limit across pending and submitted copies. The graph imports the allocation's
recorded layout, physical queue owner and writer even after completion.
Metal initializes these resources with synchronous host writes, so no GPU
token or offscreen frame is needed. Texture and mesh GPU references belong
to the published revision. Cancellation discards its publication action
while submitted resources remain pinned until their queue completes.
