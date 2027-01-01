# CK2 for reCK2

`reck2/pending` helps reCK2 load levels repeatedly and restore running scripts. It holds all of doyaGu/CK2 `sdl` up to [`ac3f71f`](https://github.com/doyaGu/CK2/commit/ac3f71f) (2026-12-31) and the changes below. We understand that upstream focuses on matching the original game. We keep extra APIs and performance changes here.

| Change | Use and effect on game results | Upstream status |
| --- | --- | --- |
| Raw frame delta | A fixed-step host can use `CKSetLastDeltaTimeFree` from `CKTimeStep.h` to supply the raw delta after the time manager has sampled its clock. Other hosts keep the original clock behavior. | Local integration. |
| Random seed | `GetRandomSeed` returns the state of the context's own random sequence, so a snapshot can continue it with `SetRandomSeed`. It draws nothing. | Local integration. |
| Unpacked files | Hosts can reuse unpacked version 8 and 9 files. A hit skips decompression and checksum verification, so the host must supply current, intact data for the same result. | [#6](https://github.com/doyaGu/CK2/pull/6) merged, then removed on 2026-12-29. |
| Profiling | Behavior, manager and parameter timers skip unnecessary clock reads when profiling is off. The process and frame times and the managers' own times are then zero. Only timing overhead should change. | [#8](https://github.com/doyaGu/CK2/pull/8) merged, then removed on 2026-12-29. |
| Object handles | Inline the object manager’s slot and lifetime check so a block can resolve each child once per update. Deleted and reused IDs still fail the lookup. | Kept here for performance. |
| New objects | `CKNewObjects` visits only new objects in a class ordered by creation time, even when IDs are reused. This saves work without changing visit order. Reset the cursor after restoring or reordering the table. | [#10](https://github.com/doyaGu/CK2/pull/10) merged, then removed on 2026-12-29. |
| Media loading | A headless context can skip image and movie decoding or use silent waves. Normal loading is the default. Scripts that inspect media can see the difference. | [#11](https://github.com/doyaGu/CK2/pull/11) merged, then removed on 2026-12-29. |
| Child order | `SetSubBehaviorOrder` restores the exact order of a graph's children without sorting. This preserves execution order on replay. | We closed [#12](https://github.com/doyaGu/CK2/pull/12) on 2026-12-30 because it adds an API. |
| Output values | `SetValueOnly` restores or resizes an output without overwriting separately saved destinations. Ordinary writes still propagate. | We closed [#13](https://github.com/doyaGu/CK2/pull/13) on 2026-12-30 because it adds an API. |
| Several contexts | Contexts can run on threads of their own. What a load, a sort or a console message kept for the process is kept per thread. A block's prototype is made once under a lock and then only read. Creating and closing a context takes turns. A reader's options have one parameter type GUID for all contexts. A context alone behaves as before. | Kept here for reCK2. |

## Upstream changes missing here

Upstream removed four of our changes on 2026-12-29. Each is back as a revert of the removal: `974e172` (unpacked files), `2a21800` (media loading), `36642ac` (profiling) and `7adf072` (new objects). Nothing else is missing.
