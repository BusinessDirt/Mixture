# Play-session scripting decision

The shared fixture needs one isolated update per player, a deterministic movement result and a one-shot click. Both [Wren](https://wren.io/embedding/) and [Lua](https://www.lua.org/manual/5.4/) offer embeddable C VMs. Compare Wren 0.4.0 with Lua 5.4.8 for this workload.

| Criterion | Lua | Wren |
| --- | --- | --- |
| Packaging | C core and auxiliary API, [MIT](https://www.lua.org/license.html) | C VM with modules and foreign methods, [MIT](https://github.com/wren-lang/wren/blob/0.4.0/LICENSE) |
| Diagnostics and limits | Protected calls, line and instruction hooks, custom allocator | Error callback, VM handles and allocator. No equivalent count hook identified in the public embedding API |
| Reload | Stage a new state and invoke create before swap | Stage a VM and rebuild call handles |
| Isolation | One state per actor, retain authored parameters outside the VM | One VM per actor with host-managed handles |
| Platform evidence | Test locally on macOS and leave Linux and Windows open | API comparison only. No native fixture execution |

Select [Lua 5.4.8](https://www.lua.org/ftp/) for the instruction hook. Archive SHA-256 4f18ddae154e793e46eeab727c59ef1c0c0c2b744e7b94219710d76f530629ae. Keep the upstream license in lua.h. Build the core and auxiliary library only. No interpreter, compiler executable or standard library modules.

Execution defaults to denied. A trusted editor session may create instances only for a disposable play world. Never persist trust. A text chunk returns three functions in order, create, update and destroy. Update receives dt, moveX, moveY, triggerPressed and speed. Return deltaX, deltaY and playClick. Apply finite results at a fixed tick after validating the entity generation. Source is limited to 64 KiB, allocations to 1 MiB per state, execution to 50,000 instructions per call. No engine pointer, filesystem, package, network or process API is exposed. Resource limits are defense in depth. Only execute projects you trust.

Reload validates a new state before disposing the previous one. Local Lua variables reset on success. Authoring properties and scene transforms survive the exchange. A failing update disables that instance. Destroy attempts are protected and occur once per successful create.
