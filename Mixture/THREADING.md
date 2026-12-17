# Thread ownership

The application thread owns window polling, event delivery, the layer stack,
scene mutation, UI, render graph recording and GPU submission. Event delivery
uses the attachment order at dispatch start. Removed layers lose their turn.
A newly attached layer starts receiving events on the next dispatch. Keep
the currently executing layer alive until its callback returns. Change the
stack outside update and render traversal.

The watcher reports filesystem changes from its own thread. The asset executor
reads files and decodes CPU data. Neither may call into layers or a graphics
device. The application pumps reload notifications after window events and
before updates. Removing a subscription also skips queued deliveries that
have not yet started. Callbacks run outside the registry lock and may remove
themselves.

Shutdown waits for GPU work before detaching layers. A consumer must remove
its subscriptions on detach. The asset manager stops the watcher, cancels
requests, joins the executor and discards undelivered notifications. It never
calls a detached renderer during teardown. Start, stop and root changes are
lifecycle operations on the application thread.

Decoded assets enter a byte-limited queue. The application calls
`PublishPending` before dispatching notifications. The default limit is eight
candidates per frame. `WaitForIdle` also publishes ready candidates and is for
the application thread. Configure upload handlers on that thread outside a
publish call. Preparation may fail or be superseded. Only a current candidate
can commit, and the commit must succeed without reentering publication.
A failed candidate leaves the previous resident asset intact. Hot reload keeps
the handle valid. Resolve it again to access the replacement. Existing shared references
remain usable after eviction. Memory counters measure decoded candidates
(including preparation) and cache entries. They exclude decoder scratch space,
GPU allocations and references retained exclusively by callers.
