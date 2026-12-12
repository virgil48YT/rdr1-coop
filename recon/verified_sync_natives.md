# Verified RDR1 Sync Native Audit

Read-only audit for the local RDR1 PC build. This file records native hashes,
available call signatures, local executable registration evidence, and script
examples. `Any` is preserved where the SDK/NativeDB do not specify a stronger
type; it must not be replaced with a guessed type.

## Local executable and native-table evidence

- Executable: `/home/mxxme/Downloads/rdr/Red Dead Redemption/RDR.exe`
- PE version resource `ProductVersion`: `1.0.42.49788435`
- SHA-256: `4d3f7a26cd22b3ead541f37f278f2d8ad905f0321d21e33e696be62c475913d7`
- Addresses below are VAs with image base `0x140000000`.
- The registration initializers load a handler address into `R8`, a 32-bit
  native hash into `EDX`, then call `0x1401E7140`. The callee stores the hash
  and handler pointer in its runtime table (the disassembly writes the hash at
  the indexed entry and the handler pointer in the following slot). A listed
  address is the initializer instruction that loads the hash; it is not the
  native's implementation address.
- Example registration sites: `IS_ACTOR_RAGDOLL` at `0x140AD2AF5`,
  `FIND_NEAREST_DOOR` at `0x1406F9C1B`, `GET_ACTOR_FROM_ACTORSET` at
  `0x140AD6719`, and `LOCATE_PHYSINSTS_OF_PARTIAL_TYPE` at `0x1406AE25F`.
- `tools/pe_recon.py` helps locate strings/xrefs, not native registrations.
  `tools/disasm_xref.py` mapped the containing initializer functions; Capstone
  was unavailable, so instruction verification used `objdump`. `tools/registry.py`
  examines named-module lookups, not native registrations.

Sources:

- Bundled SDK: `third_party/ScriptHookRDR/ScriptHookRDR-SDK.zip`, especially
  `sdk/inc/natives.h`, `sdk/inc/nativeCaller.h`, and `sdk/inc/main.h`.
- NativeDB data at commit
  [`c8a2721f1ad6e0ec5fc3b355b5dc7b75191e2c67`](https://github.com/TheRouletteBoi/rdr-nativedb-data/blob/c8a2721f1ad6e0ec5fc3b355b5dc7b75191e2c67/natives.json).
- Decompiled PC scripts at commit
  [`ef4da4f45c6594da0d325237baa569e9d1b22f23`](https://github.com/Red-Mods/RDR2-Decompiled-Scripts/tree/ef4da4f45c6594da0d325237baa569e9d1b22f23/pc_scripts).

## Pause state

| Native | Hash | Local registration VA | Declared signature |
|---|---:|---:|---|
| `UNPAUSE_GAME` | `0x0BF2CD82` | `0x1402012D1` | `void()` |
| `IS_GAME_PAUSED` | `0x57246C02` | `0x1402012E7` | `BOOL()` |

Both hashes were confirmed in the local build's registration initializers;
`UNPAUSE_GAME()` is also declared in the bundled SDK and NativeDB with no
arguments. The co-op loop calls it only while networking is enabled and the
game reports paused, leaving offline pause behavior unchanged.

## Player input lock

| Native | Hash | Local registration VA | Declared signature |
|---|---:|---:|---|
| `IS_PLAYER_CONTROLLABLE` | `0x9613C2D0` | `0x140AD5B95` | `int(Player)` |
| `SET_PLAYER_CONTROL` | `0xD17AFCD8` | `0x140AD5B27` | `void(Player, BOOL, int, BOOL)` |

Both hashes are registered in the local executable and have typed SDK/NativeDB
declarations. PC scripts call `SET_PLAYER_CONTROL(0, 0, 0, 0)` to disable player
control and `(0, 1, 0, 0)` to restore it. The HUD uses
`IS_PLAYER_CONTROLLABLE(0)` to preserve the prior state, blocking DirectInput
game actions while the modal overlay is open without re-enabling control if it
was already disabled.

## Doors

All rows below are present in the local executable's native registration
initializers. Signatures are the SDK/NativeDB declarations; `Any` remains
intentionally unresolved. Local sites are VAs.

| Native | Hash | Local registration VA | Declared signature |
|---|---:|---:|---|
| `FIND_NEAREST_DOOR` | `0x9CB5372B` | `0x1406F9C1B` | `Any(Any, Any)` |
| `GET_DOOR_FROM_OBJECT` | `0x9CE0AA24` | `0x1406F9C31` | `int(Any)` |
| `IS_DOOR_VALID` | `0x7F0F079B` | `0x1406F9C47` | `BOOL(Any)` |
| `IS_DOOR_LOCKED` | `0x19FB9518` | `0x1406F9C5D` | `BOOL(Any)` |
| `SET_DOOR_LOCK` | `0x184924E2` | `0x1406F9C73` | `void(Any, Any)` |
| `IS_DOOR_CLOSED` | `0x48659CD7` | `0x1406F9C89` | `BOOL(Any)` |
| `IS_DOOR_OPENED` | `0x211DD9D2` | `0x1406F9C9F` | `BOOL(Any)` |
| `IS_DOOR_OPENING` | `0x52BB0836` | `0x1406F9CB5` | `BOOL(Any)` |
| `IS_DOOR_CLOSING` | `0xCBA9F32C` | `0x1406F9CCB` | `BOOL(Any)` |
| `SET_DOOR_AUTO_CLOSE` | `0xD3300956` | `0x1406F9CE1` | `void(Any, Any)` |
| `SET_DOOR_CURRENT_SPEED` | `0x5BCFC899` | `0x1406F9CF7` | `int(Any, Any, Any)` |
| `OPEN_DOOR` | `0x30503E81` | `0x1406F9D0D` | `void(Any, Any, Any)` |
| `OPEN_DOOR_DIRECTION` | `0xAACB4435` | `0x1406F9D23` | `void(Any, Any)` |
| `CLOSE_DOOR` | `0x075B1736` | `0x1406F9D65` | `void(Any, Any)` |
| `CLOSE_DOOR_FAST` | `0xFEEC0767` | `0x1406F9D7B` | `void(Any)` |

PC `doorkick.c` obtains an object reference, calls
`FIND_NEAREST_DOOR(&position, 1.0f)`, then calls `OPEN_DOOR_DIRECTION` and
`SET_DOOR_CURRENT_SPEED`. Other PC scripts call `FIND_NEAREST_DOOR` with a
position reference and a radius such as `2.0f` or `10.0f`, then guard use with
`IS_DOOR_VALID`. This verifies a nearby-door query and common call order, not
an all-doors enumeration API or stronger native parameter types. PC
`rcm_bonnie1.c`/`rcm_bonnie2.c` call `SET_DOOR_LOCK(&door, 1)` to lock and
`SET_DOOR_LOCK(&door, 0)` to unlock; the scripts also guard those calls with
`IS_DOOR_LOCKED`. The same scripts use `CLOSE_DOOR_FAST(&door)` when the door
is not already closing. `doorkick.c` calls
`OPEN_DOOR_DIRECTION(&door, 1)` followed by
`SET_DOOR_CURRENT_SPEED(&door, 2.0f, 2.0f)`. These call sites verify argument
count and order while SDK/NativeDB retain `Any` for the opaque slots.

The local executable registration scan additionally confirmed
`CLOSE_DOOR_FAST` at initializer VA `0x1406F9D7B`. Door replication uses a
position probe passed to `FIND_NEAREST_DOOR` on both peers; it does not assume
door handles are portable or that the native enumerates every door.

## Nearby NPCs and actors

### ScriptHook actor enumeration helper

`worldGetAllActors(int* arr, int size) -> int` is an SDK export declared in
`sdk/inc/main.h:94`; it is **not** a game native and has no native hash or
RDR.exe native-registration site. The SDK's nearby example fills an actor
array, checks `IS_ACTOR_VALID`, skips the local player, and then processes the
remaining handles. Filter those handles by `GET_POSITION` for a radius query.
This helper supersedes the earlier assumption that the bundled SDK had no
generic actor enumeration API. The optional protocol-v6 NPC sync uses the first
relay slot as the authority, samples at most 24 valid actors within 55 m every
400 ms, and sends their enum, variation, health/dead state, position, heading,
and velocity. The peer creates local replicas and interpolates those snapshots;
the relay only forwards authority messages and does not simulate NPC state.
The replicated copies use the verified perception/reaction suppression and
stand-still controls listed below, then receive the host's movement tasks.

### Verified native calls

| Native | Hash | Local registration VA | Declared signature |
|---|---:|---:|---|
| `CREATE_ACTORSET_IN_LAYOUT` | `0x009DFC82` | `0x140AD6669` | `ActorSet(Layout, const char*, BOOL)` |
| `IS_ACTORSET_VALID` | `0x76E8975E` | `0x140AD667F` | `BOOL(ActorSet)` |
| `FIND_NAMED_ACTORSET` | `0x5454B159` | `0x140AD6695` | `ActorSet(const char*)` |
| `GET_ACTOR_FROM_ACTORSET` | `0xC5202810` | `0x140AD6719` | `Actor(ActorSet, BOOL)` |
| `GET_ACTORSET_SIZE` | `0xA24F4799` | `0x140AD672F` | `int(ActorSet)` |
| `IS_ACTOR_VALID` | `0xBA6C3E92` | `0x14027FF5B` | `BOOL(Actor)` |
| `GET_POSITION` | `0x99BD9D6F` | `0x140AD59DD` | `void(Actor, Vector3*)` |
| `GET_ACTOR_VELOCITY` | `0xAD6AF65C` | `0x14027FFDF` | `Any(Actor, Vector3*)` |
| `GET_HEADING` | `0x42DE39F0` | `0x140AD59F3` | `float(Actor)` |
| `GET_ACTOR_ENUM` | `0x0B28E9EC` | `0x14022ACF9` | `int(Actor)` |
| `GET_ACTOR_ENUM_STRING` | `0xD98CB6F6` | `0x14022AD0F` | `const char*(Actor)` |
| `IS_ACTOR_ALIVE` | `0x2F232639` | `0x140AD2AC9` | `BOOL(Actor)` |
| `IS_ACTOR_DEAD` | `0x0D798FFE` | `0x140AD2ADF` | `BOOL(Actor)` |
| `GET_ACTOR_HEALTH` | `0xF246F15D` | `0x140AD2B21` | `float(Actor)` |
| `GET_ACTOR_MAX_HEALTH` | `0xB69A84AF` | `0x140AD2B37` | `float(Actor)` |
| `CREATE_ACTOR_IN_LAYOUT` | `0x8D67F397` | `0x14022AC75` | `Actor(Layout, const char*, int, Vector2, float, Vector2, float)` |
| `DESTROY_ACTOR` | `0x8BD21869` | `0x140229BB3` | `void(Actor)` |

The SDK and NativeDB provide the declared types above. PC `train_brain.c` and
`dueling.c` use actor-set size and actor retrieval together; PC actor-creation
scripts use `CREATE_ACTOR_IN_LAYOUT`. `GET_ACTOR_ENUM` identifies the game's
actor enum/archetype, not a model hash.

`LOCATE_ACTOR_OF_TYPE` (`0xA2DEC153`, local registration VA `0x140280037`)
and `LOCATE_ACTORS_IN_VOLUME` (`0x35C8FD4A`, `0x140229ECB`) are registered,
but their SDK/NativeDB argument declarations and decompiled high-level calls
do not establish a safe raw-argument mapping on their own. Use the typed
`worldGetAllActors` helper for general enumeration unless further evidence
resolves these signatures.

## World props and objects

| Native | Hash | Local registration VA | Declared signature |
|---|---:|---:|---|
| `CREATE_VOLUME_IN_LAYOUT` | `0xA17311E4` | `0x1402298DD` | `int(Any × 12)` |
| `IS_VOLUME_VALID` | `0xBC33CEB5` | `0x14024BAEC` | `BOOL(Any)` |
| `DESTROY_VOLUME` | `0x8CAB944F` | `0x140229B9D` | `void(Any)` |
| `CREATE_OBJECTSET_IN_LAYOUT` | `0x921B5F2B` | `0x140229D29` | `int(Any, Any, Any, Any)` |
| `IS_OBJECTSET_VALID` | `0x552189FD` | `0x140229D3F` | `BOOL(Any)` |
| `LOCATE_PHYSINSTS_OF_PARTIAL_TYPE` | `0xC5E372BC` | `0x1406AE25F` | `int(Any, Any, Any, Any)` |
| `GET_OBJECTSET_SIZE` | `0xE09DE8A0` | `0x140229D6B` | `int(Any)` |
| `GET_OBJECT_FROM_OBJECTSET` | `0xBF680846` | `0x140229D81` | `Any(Any, Any)` |
| `GET_INDEXED_OBJECT_IN_OBJECTSET` | `0x50D39153` | `0x140229DAD` | `int(Any, Any)` |
| `DESTROY_OBJECTSET` | `0x3A71A589` | `0x140229E1B` | `void(Any)` |
| `GET_PHYSINST_FROM_OBJECT` | `0xDB70DF0C` | `0x14027B400` | `int(Object)` |
| `GET_OBJECT_MODEL_NAME` | `0x5C4262F9` | `0x140229633` | `const char*(Object)` |
| `GET_OBJECT_POSITION` | `0x31201B4C` | `0x14022A7A5` | `int(Object, Vector3*)` |
| `GET_OBJECT_ORIENTATION` | `0x27B7D6D6` | `0x14022A86B` | `void(Object, Vector3*)` |
| `SET_OBJECT_POSITION` | `0xC5D796F8` | `0x14022A897` | `int(Object, Vector2, float)` |
| `SET_OBJECT_ORIENTATION` | `0xC8A4EE74` | `0x14022A8C3` | `int(Object, Vector2, float)` |
| `CREATE_PROP_IN_LAYOUT` | `0xE351587D` | `0x140229977` | `Object(Layout, const char*, const char*, Vector2, float, Vector2, float, BOOL)` |

PC `dueling.c` demonstrates the sequence: create an object set, call
`LOCATE_PHYSINSTS_OF_PARTIAL_TYPE(&set, &volume, "", 1)`, process the result,
then destroy the set. PC `passenger_camp.c` and `agaveviejo.c` call
`GET_INDEXED_OBJECT_IN_OBJECTSET(index, &set)`. PC `traincarbox01_gringo.c`
creates props with a model path, position, orientation, and final boolean.
Together these verify volume-scoped physical-instance discovery and object-set
iteration, not unrestricted enumeration of every world prop.

The v11 review below corrects the volume argument layout recorded in earlier
versions of this document. The plugin matches existing movable props and skips
fixed objects.

## Ragdoll, incapacitation, and death

| Native | Hash | Local registration VA | Declared signature |
|---|---:|---:|---|
| `IS_ACTOR_RAGDOLL` | `0x3918D335` | `0x140AD2AF5` | `BOOL(Actor)` |
| `IS_ACTOR_ALIVE` | `0x2F232639` | `0x140AD2AC9` | `BOOL(Actor)` |
| `IS_ACTOR_DEAD` | `0x0D798FFE` | `0x140AD2ADF` | `BOOL(Actor)` |
| `KILL_ACTOR` | `0x8B08ECA2` | `0x140AD2A9D` | `void(Actor)` |
| `ACTOR_REPAIR_INCAPACITATION` | `0x437588E6` | `0x140AD6207` | `int(Any)` |

PC `wrestlebull.c` uses `IS_ACTOR_RAGDOLL` as a predicate. PC `rcm_merchant2.c`
checks `GET_ACTOR_INCAPACITATED`, then calls `ACTOR_REPAIR_INCAPACITATION`
before resuming a task sequence; this is recovery, not activation.
`GET_ACTOR_INCAPACITATED` (`0xEE4E2461`, local site `0x140AD621D`) is registered
and declared by the SDK/NativeDB as `int(Any, Any, Any, Any)`, but PC scripts
call it with one actor reference. Its exact invocation signature is therefore
unresolved here. No direct ragdoll activation/force native was verified from
the SDK, NativeDB, local registrations, or the inspected PC script calls.

## Raw ScriptHook invocation

The SDK exports `nativeInit(UINT64)`, `nativePush64(UINT64)`, and
`nativeCall()` in `sdk/inc/main.h:18-20`. `sdk/inc/nativeCaller.h` implements
`invoke<R>(UINT64 hash, args...)` by initializing the hash, pushing each
argument, then calling `nativeCall`. Thus a verified 32-bit native hash can be
zero-extended and invoked through the SDK; this does not verify an unknown
signature. Calls must still use the SDK's script invocation context and the
verified argument and return types.

## Replica actor AI suppression

These registrations were verified in the same local `RDR.exe` build listed
above. SDK signatures retain `Any` where the wrapper and NativeDB do not give
a stronger type. The PC script examples confirm actor-handle call sites but do
not establish a blanket way to disable all ambient schedules.

| Native | Hash | Local registration VA | SDK/NativeDB signature | PC script evidence |
|---|---:|---:|---|---|
| `AI_DISABLE_PERCEPTION` | `0x8BBB7B12` | `0x140BE8D1E` | `void(Any)` | `twinrocks_escort.c` and `event_tes_boss.c` pass an actor reference |
| `SET_ACTOR_ALLOW_WEAPON_REACTIONS` | `0x003D7C2F` | `0x140280701` | `void(Actor, BOOL)` | `cochinay_z.c` and related mission scripts set the actor reaction flag |
| `SET_ACTOR_ALLOW_WEAPON_REACTION_FLEE` | `0xBAF9D599` | `0x140280717` | `void(Actor, BOOL)` | `cochinay_z.c` sets the flee flag separately from weapon reactions |
| `AI_BEHAVIOR_SET_ALLOW` | `0x4A69F264` | `0x140C42CEB` | `void(Any, Any, Any)` | `cochinay_z.c` calls it with an actor reference and two zero arguments |
| `TASK_CLEAR` | `0x16876A25` | `0x140C181C9` | `void(Actor)` | PC scripts such as `dueling.c` clear an actor's current task before changing behavior |
| `TASK_STAND_STILL` | `0x6F80965D` | `0x140C17F8D` | `void(Actor, float, int, int)` | `nosalida.c` uses `TASK_CLEAR(actor)` then `TASK_STAND_STILL(actor, -1.0f, 0, 0)` |
| `AI_COMBAT_SET_NEW_STATE_MACHINE_ENABLED` | `0x7F73E1E8` | `0x140C3EDED` | `void(Any, Any)` | `tumbleweed.c` and `nosalida.c` pass an actor reference and `true` |
| `SET_ACTOR_STOP_UPDATE` | `0xC0F77310` | `0x140AD651F` | `int(Actor, BOOL)` | No confirming PC call found; effects on animation and scripted transform updates are unknown |

The PC-script reference is commit
[`ef4da4f45c6594da0d325237baa569e9d1b22f23`](https://github.com/Red-Mods/RDR2-Decompiled-Scripts/tree/ef4da4f45c6594da0d325237baa569e9d1b22f23/pc_scripts).
`AI_DISABLE_PERCEPTION` is used on hostage/boss actors. In `cochinay_z.c`,
weapon-reaction settings are applied as separate controls; the script then
calls `AI_BEHAVIOR_SET_ALLOW(actor, 0, 0)`. The behavior identifier and the
meaning of that final combination are not resolved by the SDK/NativeDB types.
PC scripts also use `TASK_STAND_STILL(actor, -1.0f, 0, 0)` as a persistent idle
task. They enable the combat state machine with
`AI_COMBAT_SET_NEW_STATE_MACHINE_ENABLED(actor, true)`; no script evidence
shows that disabling this switch disables all actor AI.
`AI_DISABLE_PERCEPTION`, weapon-reaction suppression, and `TASK_CLEAR` are
verified controls. A persistent stand-still task can replace idle wandering,
but none of these proves that all ambient schedules are permanently disabled.
Do not treat the opaque `AI_BEHAVIOR_SET_ALLOW` arguments, the combat-state-
machine toggle, or `SET_ACTOR_STOP_UPDATE` as a safe blanket AI-off switch
without further signature/behavior verification.

## Mount detection and actor attachment

The following mount natives are registered in the local executable. Registration
addresses are initializer VAs, not handler implementation addresses. The SDK
declares `Mount` as `int` in `sdk/inc/types.h:20`.

| Native | Hash | Local registration VA | SDK/NativeDB signature | PC script evidence |
|---|---:|---:|---|---|
| `IS_ACTOR_RIDING` | `0xA6BBE769` | `0x140291F09` | `BOOL(Actor)` | PC scripts query rider state |
| `IS_ACTOR_MOUNTED` | `0xA3AB3708` | `0x140291F35` | `BOOL(Actor)` | `twinrocks.c` checks the mount actor |
| `GET_RIDER` | `0x88A283E5` | `0x140291F4B` | `Actor(Mount)` | Registered and typed; no confirming call site found |
| `GET_MOUNT` | `0xDD31EC4E` | `0x140291F61` | `Mount(Actor)` | PC scripts obtain a mount from an actor |
| `ACTOR_MOUNT_ACTOR` | `0xC28242F4` | `0x140291F8D` | `void(Actor, Actor)` | PC scripts pass rider, then mount actor |
| `TASK_MOUNT` | `0xB6131204` | `0x140C17DD5` | `void(Any, Any, Any, Any, Any, Any)` | PC calls show rider, mount, then `0, 1, mode, 2147483647`; some task-sequence calls pass `false` in the first slot |
| `TASK_DISMOUNT` | `0x5DEF5C4A` | `0x140C17A65` | `void(Any, Any)` | PC task-sequence calls pass `false, 1`; this does not establish a direct actor parameter |
| `ACTOR_DISMOUNT_NOW` | `0x0666B436` | `0x140AD6325` | `void(Actor)` | No PC call site found |
| `GET_ACTORS_HORSE` | `0x8DDE894F` | `0x140C43087` | `Actor(Actor)` | `twinrocks.c` calls it with the player actor |

`GET_ACTOR_ENUM`, `CREATE_ACTOR_IN_LAYOUT`, `GET_POSITION`, `GET_HEADING`,
and `SET_ACTOR_RIDEABLE` have their own SDK declarations; actor enum is an
archetype identifier, not a model hash. The current evidence supports reading
the rider's horse actor and enum, creating an actor from that enum, querying
mounted state, and attaching a rider. `TASK_MOUNT`/`TASK_DISMOUNT` retain
opaque `Any` signatures; do not guess task-sequence flags or timing arguments
for direct use. Although `ACTOR_DISMOUNT_NOW` has a typed SDK wrapper and a
local registration, no inspected PC script demonstrates its behavior.

## Intent-driven movement and host-world clock/weather

The local executable registers all natives below. Each VA is the initializer
instruction loading the hash into `EDX`; the initializer calls the table
registration routine at `0x1401E7140`. Signatures are the SDK/NativeDB
declarations. `Any` is retained where those sources do not resolve a stronger
type.

| Native | Hash | Local registration VA | SDK/NativeDB signature | Decompiled script evidence |
|---|---:|---:|---|---|
| `TASK_OVERRIDE_SET_MOVESPEED_ABSOLUTE` | `0xCE843315` | `0x140C18221` | `void(Any, Any)` | Xbox 360 `mp_race.c` passes an actor-like value and speed; PC call site not found |
| `TASK_OVERRIDE_CLEAR_MOVETYPE` | `0x9B9C8628` | `0x140C181DF` | `void(Any)` | PC `rcm_water3.c` and `rcm_lights4.c` pass an actor reference |
| `SET_ACTOR_ANIM_PHASE_LOCK` | `0xB03616C2` | `0x140CE01DB` | `void(Any, Any)` | PC `fivefingerfillet.c` passes an actor reference and a phase value |
| `RELEASE_ACTOR_ANIM_PHASE_LOCK` | `0xAEBAE989` | `0x140CE01F1` | `void(Any)` | PC `fivefingerfillet.c` passes an actor reference |
| `GET_TIME_OF_DAY` | `0x4E1DE7A5` | `0x140657C6D` | `int()` | PC horseshoes scripts read the time handle |
| `SET_TIME_OF_DAY` | `0xAD03186C` | `0x140657D07` | `void(int)` | PC poker scripts pass `MAKE_TIME_OF_DAY(...)` |
| `GET_MINUTES_FROM_TIME_OF_DAY` | `0x7C3D1193` | `0x140657B7B` | `int(int)` | PC `pause.c` and `pr_end.c` pass a time value |
| `GET_WEATHER` | `0xEA026ED9` | `0x1406FA861` | `int()` | PC `campfire04_gringo.c` and `campfire05_gringo.c` query it |
| `SET_WEATHER` | `0x456D7F38` | `0x1406FA84B` | `void(int, int)` | PC `pressstart.c` and `fivefingerfillet_esc_teleport.c` pass weather and transition values |

These registrations and script call sites verify the names, hashes, argument
counts, and declared signatures. The two `Any` arguments on the movement-speed
and animation-phase calls remain opaque in SDK/NativeDB; the examples support
the usage above but do not establish more precise C++ types.

## Bounty and wanted-state access

No verified native read/write pair for player bounty or wanted level was found
in the bundled SDK, NativeDB, local registrations inspected for this audit, or
the searched PC scripts. In particular, do not treat the HUD-only
`WANTEDFX_SET_LEVEL` as authoritative game state.

The SDK declares `GET_SAGPLAYER_STAT_INT(Any) -> int` and
`SET_SAGPLAYER_STAT_INT(int, float) -> int`. PC save scripts call the getter
with generic statistic indices (including 0 through 7), but neither the
NativeDB entry nor those call sites identify an index as bounty/wanted state;
the setter has no confirming PC call site. These generic statistics are not
evidence for a bounty accessor or a safely typed setter, so bounty sync remains
blocked pending a named field/signature or another verified state path.


## Protocol v9 action and visibility evidence

The hashes below were checked against the bundled SDK, the NativeDB data
referenced above and immediate hash loads in the local PC executable. These
checks establish call-site evidence, not in-game behavior. The listed files
are in the [PC scripts](https://github.com/Red-Mods/RDR2-Decompiled-Scripts/tree/ef4da4f45c6594da0d325237baa569e9d1b22f23/pc_scripts).

| Call | Hash | Evidence |
|---|---|---|
| GET_DRAW_ACTOR | `0x085A9CA6` | `grave01.c` checks the draw flag |
| GET_LAST_ON_SCREEN_TIME_FOR_ACTOR, GET_CURRENT_GAME_TIME | `0x2B8C3258`, `0x5842B9D1` | `event_law_repsonse_ai.c` subtracts the actor timestamp from game time |
| GET_OBJECT_NAMED_BONE_POSITION, CAMERA_PROBE | `0x30516389`, `0x720F2CA7` | `hitchingpostscript.c` reads the head from an actor and checks an obstruction with flag 6 |
| IS_ACTOR_SHOOTING, IS_ACTOR_RELOADING | `0x4B441DC4`, `0x39C518DB` | `ranch01.c` queries both on the player |
| ACTOR_GET_WEAPON_AMMO, GET_RETICLE_TARGET_POINT | `0x43DEDFAE`, `0x8AE7281E` | `agaveviejo_z.c` reads ammo and `fort01.c` fills a vector from the reticle |
| GET_ACTOR_AXIS | `0x294A5549` | `anthro01.c` reads axis 2. This estimates NPC facing only. |
| TASK_SHOOT_AT_COORD | `0x601C22E3` | `event_law_repsonse_stickup.c` uses actor, vector and float duration. A short duration is a playback heuristic. |
| IS_ACTOR_HUMAN | `0x882C84DC` | `beat_crime_holdup.c` checks an actor |
| SET_ACTION_NODE_FOR_ACTOR, IS_ACTION_NODE_PLAYING | `0x5A795F3A`, `0x7B19DEC6` | `event_bountyhunter.c` uses StaggerFall on the player. `home02_son01.c` selects a hat idle. `armwrestling.c` checks named nodes. |
| DESTROY_AMBIENT_ACTORS_IF_POSSIBLE | `0xB09D5B43` | `event_player_in_jail.c` calls it with no arguments |
| UI_ISACTIVE | `0xB1FDB70D` | `blackwater_mp_gy.c` queries nPauseMenu |

No ragdoll activation native or full skeleton writer was verified. The
stagger action lets the local engine choose the reaction. The SDK's
FIRE_PROJECTILE declaration disagrees with PC script usage for the second
argument, so v9 uses a shooting task instead.

## v10 current mount and native menu

The supplied PC devkit for build 49788435 distinguishes the ridden mount
from the owned horse in MODDING_GUIDE.md section 2.5. Its extracted script
calls confirm these argument counts. The plugin continues to use the
ScriptHook game thread for all calls.

| Native | Hash | Arguments |
|---|---|---|
| GET_MOUNT | 0xDD31EC4E | 1 |
| ACTOR_DISMOUNT_NOW | 0x0666B436 | 1 |
| KILL_ACTOR | 0x8B08ECA2 | 1 |
| TASK_GO_TO_COORD | 0x8C574832 | 3 |
| TASK_OVERRIDE_SET_MOVESPEED_ABSOLUTE | 0xCE843315 | 2 |
| IS_PLAYER_CONTROLLABLE | 0x9613C2D0 | 1 |
| SET_PLAYER_CONTROL | 0xD17AFCD8 | 4 |

The script corpus checks PauseScene with UI_ISACTIVE. In mp_scripts/pause.asm
offset 0x29D6, PauseMenuScene is the argument to UI_POP. The plugin checks
that layer for visibility too. It never pops it. This evidence establishes
the layer names and call shapes. A two-PC test is needed to verify that the
native menu remains interactive as simulation resumes.

## v11 PC devkit review

The local build 49788435 devkit contains 864 script listings. The checker
counted 911,415 native calls with a hash and argument count, then compared
the plugin's direct calls and vector reads against the most common count for
each hash. The input helpers IS_BUTTON_DOWN and IS_RIGHT_MOUSE_DOWN and the
projection helper _TRANSFORM_WORLD_TO_SCREEN have no matches in the listings.
Counts alone cannot verify types, pointer layouts or in-game behavior.

The repo PE reader and Capstone were used to inspect the installed
1.0.42.49788435 executable at the handler RVAs from the kit. The VM uses
eight-byte argument slots. These observations apply to this build.

| Native | Evidence | Change |
|---|---|---|
| CAMERA_PROBE | All 5 script calls use 7 slots. Handler 0x355C20 reads the output pointer, two packed vectors, owner and flag through offset 0x30. | Pass each input as XY and Z. |
| CREATE_VOLUME_IN_LAYOUT | 9,842 calls use 9 slots. One listing reports 20. Handler 0x22BD30 reads three packed vectors through offset 0x40. | Pass layout, name, shape and three XY/Z pairs. |
| _TRANSFORM_WORLD_TO_SCREEN | Handler 0x202D10 writes two float outputs without setting the native return slot. | Validate screen coordinates and bone order directly. |
| GET_PLAYER_ACTOR | 2,855 calls supply one argument. This handler reads the local controller directly. | Pass Story Mode slot zero to match the script convention. |
| GET_PROP_FROM_OBJECT | Handler 0x22B680 checks the object and returns its handle on a prop match. | Require a matching prop and check IS_PROP_FIXED before moving it. |
| IS_ACTOR_HORSE and GET_RIDER | The PC scripts use one argument and one result for each. | Check horse type and occupancy before mounting a replicated NPC. |
| IS_ACTOR_DRUNK and SET_ACTOR_DRUNK | 172 reads and 31 writes agree with the SDK signatures. | Replicate the state and apply changes on transitions. |

The kit's multiplayer examples include host decisions and per-script session
messages. The existing Story Mode relay maintains its own entity ownership.
Script examples alone do not establish an active native multiplayer session
or a way to copy a complete physics pose.
