# Agent handoff: RDR1 co-op

Last updated: 2026-12-06

This note records the user's project constraints, decisions, research, implementation history, and remaining verification needs so another agent can continue without relying on chat history. Repository evidence and the current source take precedence over this summary if they differ.

## Current repository state

- Repository: `virgil48YT/rdr1-coop`
- Current working branch: `sebialex1-project-exploration`
- HEAD: `05136c6642f7926b641f58678ea662108727a068` (`Disable player controls while co-op HUD is open`)
- At handoff creation, `origin/master` and `origin/HEAD` point to the same commit. The current working tree was clean before this file was added.
- The feature-branch remote-tracking ref is 24 commits behind the local branch; the local branch includes the commits listed below. Do not mistake that stale tracking ref for `origin/master`.
- Target game: Red Dead Redemption 1 PC build `1.0.42.49788435`.
- The user has supplied the ScriptHookRDR SDK ZIP, confirmed permission to include it, and it is committed at `third_party/ScriptHookRDR/ScriptHookRDR-SDK.zip`.

## User requirements and decisions

1. Preserve the Windows C++20, ScriptHook/native-driven UDP actor-replication architecture. Do not hook or replace Rockstar's RAGE networking stack.
2. Keep `coop_server.cpp` a relay. Do not move RDR game simulation or native/gameplay logic into the standalone server.
3. Use evidence from the local RDR1 executable, bundled SDK, NativeDB, and PC scripts before calling natives. Do not invent hashes, signatures, or raw argument layouts when evidence is incomplete. Permanent findings belong in `recon/verified_sync_natives.md`.
4. The original implementation order was:
   - Preserve reconnect/health changes and save native research.
   - Fix on-foot sync and replica AI.
   - Add mount/bounty sync, then pause for in-game testing.
   - Later, the user explicitly resumed the deferred door, NPC, and prop work. Those three features are now implemented as separate commits.
5. The user chose mount-only rather than speculative bounty sync when research did not find a verified bounty getter/setter. Bounty/wanted sync remains unimplemented.
6. Door, NPC, and prop sync must have independent runtime toggles and must not regress core player sync. They are currently default-off.
7. The release workflow must **not autostart**. The user explicitly said not to make it automatic after an earlier failed run. Keep it `workflow_dispatch`-only, and do not dispatch it unless the user asks.
8. The user has repeatedly asked to preserve newer `master` changes before pushing. Fetch/inspect the remote and use normal fast-forward pushes only; never force-push or overwrite remote work.
9. The user wants work committed and pushed when requested, and one isolated commit per planned step. The latest request is a handoff for another agent; no feature work is currently pending.

## Commit and feature history

Commits currently included in HEAD, in chronological order:

| Commit | Summary |
|---|---|
| `afade09` | Initial UDP replication fixes and release workflow |
| `4ae0ebe` | Ped variation, task, and reliable-event replication |
| `1f190c8` | README update from master |
| `4850555`, `405cd7e` | Integrated replication changes while preserving newer master history |
| `047f67e` | Fixed manual Windows release workflow (MSVC/Ninja) |
| `3991360`, `55989c0` | Added and refined compiler caching with sccache |
| `84f2bae` | Vendored the supplied ScriptHookRDR SDK ZIP |
| `76895ad` | Integrated master intent-driven locomotion and host clock/weather sync |
| `6b4ed24` | Preserved reconnect/health baseline and native audit |
| `fdce3ec` | Fixed replicated-player buffering and AI behavior |
| `81694d2` | Added mount sync |
| `f8d4900` | Merged master sync improvements |
| `11575f0` | Fixed host world relay path |
| `6801b41` | Reset stale relay stream state on reconnect |
| `730879a` | Exposed remote health application for the plugin |
| `f2ed2d5` | Added toggleable door synchronization |
| `5f4f8f5` | Added host-authoritative NPC synchronization |
| `f612ffe` | Added toggleable prop synchronization |
| `1d3226d` | Allowed remote devices to connect to the relay |
| `544f3f8` | Kept co-op active when Escape pauses the game |
| `293b64b` | Consumed keyboard input while the HUD is active |
| `390f2bf` | Suppressed mouse messages while the HUD is visible |
| `05136c6` | Disabled player control while the HUD is open |

The latest change also updated `README.md` and appended the two player-control natives to the audit. It was pushed to `master`.

## Architecture and implemented behavior

- `RDRCoop.asi` is the game plugin; `RDRCoopServer` is a standalone UDP relay/test server. The game uses ScriptHookRDR natives and its actor system; the relay only authenticates/routes protocol messages.
- The relay listens on all interfaces in multiplayer mode so another device can connect. Solo mode remains loopback-only. For another device, use the server PC's LAN/Radmin IPv4 and allow inbound UDP 27015; `0.0.0.0` is a bind address, not a client destination.
- The protocol is currently **v7** (`src/coop_live.hpp`). Both clients and server must use compatible builds.
- State sends use a monotonic fixed sender tick of about 34 ms (~29.4 Hz); the client drains nonblocking UDP input and preserves accepted samples; the relay forwards State datagrams immediately rather than batching them.
- Motion uses timestamped interpolation and playout buffering. Current documented defaults are 133 ms playout delay, 125 ms maximum extrapolation, and a 9 m hard-snap threshold. Mount attachment/model changes and large discontinuities reset histories.
- The host/first player publishes world clock/weather, which the joining client applies. Host authority is also used for NPC/prop snapshots.
- Reconnect logic sends/echoes heartbeats, preserves guest identity/challenge, reuses the same seat, and resets stale stream/tick history. This prevents a one-client timeout/rejoin from creating a second peer and echoing that client's own pose back to it.
- Remote player replicas have verified perception/weapon-reaction suppression and persistent idle standing behavior. Movement is still driven by game-native tasks/replica logic; visual animation phase and foot placement are not guaranteed to match exactly.
- Health/damage/death relay support exists, and remote replicas are no longer invulnerable. This is not a full authoritative combat/ragdoll simulation: hit attribution, limb damage, hit reactions, and ragdoll activation remain incomplete.
- Mount state, mount archetype, pose/velocity, and rider attachment are synchronized. Horse whistling is not synchronized.
- Door sync is disabled by default; enable `[Sync] Doors=1`. It probes nearby positions and sends observed lock/open changes, with repeat delivery and local echo suppression.
- NPC sync is disabled by default; enable `[Sync] Npcs=1`. The first peer is authority; it enumerates nearby actors using the ScriptHook helper, sends throttled snapshots, and the receiving peer creates AI-suppressed replicas.
- Prop sync is disabled by default; enable `[Sync] Props=1`. The authority scans a bounded volume and sends moved props. The receiver matches already-streamed props by model and original position; it does not spawn props absent from the local world.
- Missions/quests and bounty/wanted state remain unsynchronized. Both players are still in Story Mode and share a deterministic host world schedule; this is not a hosted game mode.

## Native research

The detailed audit, evidence, and unresolved signature caveats are in `recon/verified_sync_natives.md`. It covers local executable registration evidence, SDK declarations, NativeDB, PC script call sites, raw ScriptHook invoker feasibility, doors, actor enumeration, props, ragdoll, AI suppression, mounts, bounty, and player input control.

Key points:

- The local RDR.exe build is the source of truth. Native addresses in the audit are registration-initializer VAs, not necessarily native handler implementation addresses.
- `worldGetAllActors(int* arr, int size) -> int` is a ScriptHook SDK export (not a game native) and is used by NPC sync.
- Confirmed AI suppression natives include `AI_DISABLE_PERCEPTION` (`0x8BBB7B12`), `SET_ACTOR_ALLOW_WEAPON_REACTIONS` (`0x003D7C2F`), `SET_ACTOR_ALLOW_WEAPON_REACTION_FLEE` (`0xBAF9D599`), `TASK_CLEAR` (`0x16876A25`), and `TASK_STAND_STILL` (`0x6F80965D`). Do not claim a verified blanket ambient-schedule-off native.
- Mount functions including `IS_ACTOR_RIDING`, `GET_ACTORS_HORSE`, and `ACTOR_MOUNT_ACTOR` are verified and recorded in the audit.
- No verified bounty/wanted read/write path was found. Do not infer a bounty stat index or use a HUD-only wanted-level effect as game state.
- No verified ragdoll activation native was established. `IS_ACTOR_RAGDOLL` is a check, not an activation call.
- Door and volume/prop natives are documented in the audit. Preserve its caveats about opaque `Any` arguments and confirmed script call orders; do not make unverified raw calls.
- The pause/input audit also verifies:
  - `UNPAUSE_GAME` `0x0BF2CD82`, local registration VA `0x1402012D1`, `void()`.
  - `IS_PLAYER_CONTROLLABLE` `0x9613C2D0`, VA `0x140AD5B95`, `int(Player)`.
  - `SET_PLAYER_CONTROL` `0xD17AFCD8`, VA `0x140AD5B27`, `void(Player, BOOL, int, BOOL)`.
  - PC scripts use player index 0 and `(0,0,0,0)` to disable / `(0,1,0,0)` to enable control.

## HUD and gameplay input fix

- Escape during an active co-op session is actively unpaused; offline pause behavior is preserved.
- The ScriptHook keyboard callback is notification-only, so a thread-specific `WH_KEYBOARD` hook routes HUD keys and suppresses game keyboard messages while the HUD is visible. A `WH_MOUSE` hook suppresses mouse messages too.
- The executable imports `DirectInput8Create`; message hooks alone might not suppress DirectInput-polled gameplay inputs. The latest commit uses `IS_PLAYER_CONTROLLABLE(0)` to remember prior state and `SET_PLAYER_CONTROL(0, FALSE, 0, FALSE)` while the HUD is visible, restoring control when hidden if it was previously controllable.
- The HUD starts visible. `F9` hides/shows it; `F11` opens it and edits the server IP; `F12` cycles character; arrows/Tab/Enter navigate; Escape cancels editing or closes it. Hiding the HUD restores normal gameplay input.
- This fix has not yet been verified in-game on Windows. The user specifically reported that mouse binds had remained active before the DirectInput-aware lock was added; an in-game check is still valuable.

## Build, workflow, and validation status

- `.github/workflows/build-release.yml` is `workflow_dispatch` only, targets `windows-latest` x64 Release with MSVC/Ninja, uses `sccache` with GitHub Actions cache, builds/tests before packaging, and publishes artifacts/releases with generated notes. It extracts the committed SDK ZIP.
- A prior run failed because the Visual Studio generator could not be found; replacing the generator setup with MSVC environment setup plus Ninja fixed the configuration.
- Successful Windows workflow run: [47579204343](https://github.com/virgil48YT/rdr1-coop/actions/runs/47579204343). It built the plugin, ran `coop_udp_test` and all three CTest cases, and published release [build-730879a](https://github.com/virgil48YT/rdr1-coop/releases/tag/build-730879a). This run predates the later door/NPC/prop and HUD-input commits; it does not verify the current HEAD.
- Local environment has no CMake or Windows cross-compiler. Portable `g++` reference checks passed during earlier sync work and after the latest HUD change. The latest HUD commit's check was `git diff --check` plus compiling/running `src/coop_reference.cpp`, which printed `Reference wire and session checks passed`.
- Do not describe the current post-`730879a` changes as Windows-built or in-game-tested unless a new manual workflow run or real Windows test has been performed.

## Follow-up cautions

- `README.md` has stale/inconsistent status text: its introductory protocol line says v6 although `src/coop_live.hpp` says v7; its "Rough" section says interactive props are unsynchronized even though partial moved-prop matching sync exists. Correct this only as a focused documentation fix when appropriate.
- The feature is experimental. Keep prop and NPC sync disabled by default unless the user chooses otherwise.
- Reinspect the current source and remote branch before making any change. Never blindly replay stale checkpoint claims: the project advanced after those checkpoints, including commits `f2ed2d5` through `05136c6`.
- The manual workflow has not been started for the current HEAD. Do not start it automatically.
- No active source change was pending at handoff time; the next agent can begin from the clean pushed HEAD and should use the existing audit/tests rather than re-researching everything.
