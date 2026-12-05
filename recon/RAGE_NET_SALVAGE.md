# RDR1 PC — RAGE remnant networking: recon results and probe

Target: `E:\Red Dead Redemption\RDR.exe`, PE32+ x64, image base `0x140000000`,
image size `0x5A5EC000`, entry `0xF4A2D8`, 9 sections, `.text` = `0x1000..0x104B140`.
Build tag at `.rdata 0x1E722D8`:
`rdr_v42_pc-49788435_win64_rgsc_final_code_pc_submission_rsg_weekly_vanilla_ww.pdb`.

All RVAs below were produced by `tools/pe_recon.py`, `tools/disasm_xref.py`,
`tools/callers.py`, `tools/cluster.py` and `tools/msg_factory.py`, then
byte-verified against the retail binary. Function boundaries come from the
73,365 surviving `.pdata` RUNTIME_FUNCTION entries.

## Verdict up front

The netcode is **not** a set of disabled stubs with a GameSpy backend behind a
flag. Concretely:

* The RAGE session/object layer is present and largely intact — classes, name
  accessors, message types, ownership event names, session layout code.
* The **transport provider is gone**. `RDR.exe` imports no `ws2_32`,
  `winhttp` or `wininet` (28 imported DLLs, none of them socket-related) and
  contains no `WSAStartup`/`ws2_32` string. The only surviving socket
  reference is a *named module lookup*: `"snuSocket"` is resolved through a
  registry vtable slot (`call [rax+0x80]`). Whatever used to answer that lookup
  (RGSC / platform layer) is not in this install — the folder has no `rgsc*`
  DLL, and the build tag confirms the `rgsc` platform branch.
* GameSpy is almost entirely absent: one lowercase-insensitive match,
  `"Gamespy"` at `.rdata 0x1CB0ED0`, referenced only from a UI/config function
  at `0x480C60`. No `gpsz`, `qr2`, `peerchat`, `gcdmaster`, `sake` strings.

So "stub out GameSpy" is not the lever. The lever is **providing the
`snuSocket` module** that the engine asks for by name, and then driving the
session layer that is already in the binary. That reorders the plan:
implement a `snuSocket` provider, not a GameSpy shim.

## Confirmed engine map

| What | RVA | Evidence |
|---|---|---|
| `"snuSocket"` string | `0x1CACEE0` | single xref at `0x42FB75` |
| `snuSocket` acquire/release site | `0x42FAEA..0x42FB9B` | `mov rax,[rcx]; lea rdx,"snuSocket"; call [rax+0x80]` |
| `"NetSession"` string | `0x1CBA0D8` | xref `0x49F510` |
| NetSession type-name accessor | `0x49F510` | `lea rax,"NetSession"; ret` |
| NetSession destroying destructor | `0x49F520..0x49F56B` | refcount decs, vtable install, clears `+0xC0`, `operator delete(this, 0x190)` |
| NetSession object size | `0x190` | `mov edx,0x190` before the `0xF49B1C` IAT thunk (delete) |
| Shared base vtable | `0x1C82F88` | 61 code slots / 22 distinct fns; 56 install sites across `0x219230..0x21C650` |
| Layout handle stored at `[obj+0xC0]` | `0x1C7A580` | descriptor: `{fn 0x1E9C00, data 0x1E9B40, data 0x1E9BE0}` |
| `"NetSesssionLayout"` (engine typo) | `0x1CBBC78` | xrefs `0x471606`, `0x4D4F26` |
| Session layout builder | `0x4714FD..0x471751` | allocates `0x4C`-byte layout with 8 pointer slots, stores at `[this+0x14A0]` |
| `"RdR2NetClient"` string | `0x1CBA2D8` | xrefs `0x49FB90`, `0x4A2C8F`, `0x4B0531/0x4B053E`, `0x4B1B7F` |
| RdR2NetClient registration/factory | `0x4B1B20..0x4B1DF6` | builds name+size record, `mov r8d,0x1B0`, registry call `0x4F2EE0` |
| RdR2NetClient size | `0x1B0` | same site |
| RdR2NetClient name formatter | `0x4B04F0..0x4B055D` | `"RdR2NetClient(%s)"` / `"RdR2NetClient(<0x%I64x>)"` |
| Net manager (owns client creation) | `0x4A2862..0x4A50AC` | 10,314-byte function |
| Client creation call | `0x4A4F6E` | `call 0x4B1B20` |
| Client singleton global | `0x2B5B470` (`.data`) | `mov [0x2B5B470], rcx` at `0x4A4FE0` |
| Client init null-branch | `0x4A4FF2` | `test rcx,rcx; je 0x4A500A` skips client init |
| `"Gamespy"` string | `0x1CB0ED0` | xref `0x480C95`, fn `0x480C60`, callers `0x481EE0`, `0x4D9410` |

Object model, as far as the binary supports:

```
class NetSession                     sizeof 0x190
  +0x000  vptr -> shared base vtable 0x1C82F88 (destructor restores this)
  +0x02D  flags byte (bit 0x20 tested by the destructor)
  +0x0C0  layout handle -> descriptor 0x1C7A580
          (builder at 0x4714FD allocates 0x4C bytes: 8 qword slots + counters,
           kept in the owner's +0x14A0 field)
```

`0x1C82F88` is the base, not the leaf vtable: the destructor only restores it,
and 56 other sites install it. The derived vtable is built dynamically, which
is why RTTI does not enumerate RAGE classes — only 58 type descriptors survive
and all of them are MSVC stdlib/audio types.

## Surviving `snu*` message classes

Registered message type names (no direct code xrefs: they are consumed through
name tables in `0x22DD600..0x22E0000`, entries 0x38 bytes apart):

```
snuSocket                      0x1CACEE0
snuConnectionQosMessage        0x1CAD7C8
snuConnectionQosMessageAck     0x1CAD7A8
snuGamerDataSyncMsg            0x1CADA28
snuGamerMuteMsg                0x1CADA40
snuGamerUnmuteMsg              0x1CADA50
snuHostDataSyncMsg             0x1CADAF8
snuMsgGroupJoinCommand         0x1CAEC68
snuMsgGroupJoinResponse        0x1CAEC80
snuMsgGroupJoinRequest         0x1CAEC98
```

Plus the replication/ownership vocabulary, all present as strings backed by
pointer tables (e.g. `0x22DF960`):

```
NetObjectManager::NetObjectRequestOwnershipMultipleEvent
NetObjectManager::NetObjectTransferOwnershipMultipleEvent
NetObjectManager::NetObjectGrantOwnershipMultipleEvent
NetObjectManager::NetObjectRejectOwnershipMultipleEvent
NetObjectManager::NetObjectOwnershipMultipleDeniedEvent
NetObjectNotInGC, NetReadyForObjects, NetBandWithAllowanceMsg
NetSesssionLayout, NetPlayersList, NetPlayerCtxtMenu
ReplicationMode, ReplicationEnable, ReplicationTrack
rdrNetworkingMenu, rdrNetStatsMachine, multiplayerIcons
```

## Surviving `NET_*` script natives

154 `NET_*` natives are still declared with live hashes (full table:
`recon/net_natives.md`, extracted from `Natives.h`). The replication-relevant
subset, which is what a hybrid shim must drive rather than replace:

| native | hash |
|---|---|
| `NET_SET_NODE_REPLICATION` | `0xA4B5275C` |
| `NET_REQUEST_OBJECT` | `0x68EC589D` |
| `NET_OBJECT_REPLICATION_MODE_START` | `0x47C5E353` |
| `NET_OBJECT_REPLICATION_MODE_END` | `0x3932B786` |
| `NET_OBJECT_GET_REPLICATION_MODE` | `0x138F38AC` |
| `NET_OBJECT_SET_REPLICATION_MODE` | `0x3E509DF1` |
| `NET_OBJECT_LOCK_OWNERSHIP` | `0x8C7E41E2` |
| `_NET_SET_REPLICATE_ALWAYS_TO_LAYOUT` | `0x1306549E` |
| `_NET_SET_LAYOUT_OBJECTS_REPLICATE_TO_LAYOUT` | `0x5C4CAE3A` |
| `NET_GET_SESSION_GAMER_COUNT` | `0x7AB65B0C` |
| `NET_IS_SESSION_CLIENT` | `0xFF65A07C` |
| `NET_IS_ONLINE_AVAILABLE` | `0x5FF2BAE0` |
| `NET_START_NEW_SCRIPT` | `0x84D6F8A7` |
| `NET_SCRIPTMSG_REGISTER_HANDLER` | `0x9253CC79` |
| `NET_SCRIPTMSG_SEND` | `0x5E985228` |
| `NET_SCRIPTMSG_GETNEXT` | `0xB13DD691` |

## Exact stub points, ranked

1. **`snuSocket` provider (the real blocker).** `0x42FB75` calls
   `[vtable+0x80]` on the object at `[owner+0x1878]` with the name
   `"snuSocket"`. No in-process implementation answers it because the module
   is simply absent. Hook `0x42FAEA` to confirm at runtime that the returned
   interface is null, then supply a provider whose object exposes the same
   vtable shape.
2. **Client bring-up null branch.** `0x4A4FE0` publishes the client to
   `0x2B5B470`; `0x4A4FF2` skips initialisation when the factory returned null.
   Watch `0x4B1B20`'s return: if it is null, the session stack stops here, and
   that is the second thing a provider has to satisfy.
3. **Session lifecycle.** `0x49F520` is the only observable teardown anchor
   with a valid prologue; it tells you the object size (`0x190`), the base
   vtable it restores, and that the layout handle lives at `+0xC0`.
4. **Not hookable as-is:** the net manager (`0x4A2862`) and the layout builder
   (`0x4714FD`) both begin mid-flow (they use incoming `rax`/`rdi`), so
   `MH_CreateHook` must not be pointed at them. Reach them through the call
   sites that do have prologues.

## The probe

`RDRNetProbe/src/rdr_net_probe.cpp` → `RDRNetProbe/build/Release/RDRNetProbe.asi`
(x64, 210 KB, imports only `scripthookrdr.dll`, `ws2_32.dll`, `kernel32.dll`).

What it does on attach:

* Validates the build tag (`49788435` inside the PDB tag string) and all five
  anchor strings. If anything mismatches it refuses to hook.
* Validates each hook target's first bytes before patching; a mismatch logs
  `SKIP <name>: prologue mismatch` and leaves the game untouched.
* Installs MinHook detours (all prologue-verified):

| hook | behaviour |
|---|---|
| `NetSession::~NetSession` `0x49F520` | logs `this`, flag, vtable RVA, `[this+0xC0]` before the body; never dereferences the object after |
| `RdR2NetClient` factory `0x4B1B20` | logs all four register args in/out, so a `null` return is visible |
| `RdR2NetClient` name `0x4B04F0` | logs the formatted client name (`RdR2NetClient(<0x…>)` / `(%s)`) — identifies peers |
| `snuSocket` acquire `0x42FAEA` | logs the lookup and explicitly flags a null result as "backend not present" |

* `F10` — host intent: dumps the client singleton at `0x2B5B470`, hook counters,
  the 61 slots of the shared base vtable as RVAs, the layout descriptor's first
  three entries, and which net-relevant modules are actually loaded.
* `F11` — join intent: the same snapshot plus a LAN UDP self-test on port
  27015 (bind on loopback, send/recv round trip), which separates "the engine
  has no transport" from "this machine has no usable UDP path".

Output goes to `RDRNetProbe.log` next to `RDR.exe`; the DLL also writes to
`RDRNetProbe.log` only — it never touches `RDRCoop.log`.

### Install and run

```
copy RDRNetProbe\build\Release\RDRNetProbe.asi "E:\Red Dead Redemption\plugins\RDRNetProbe.asi"
```

Then start the game and press F10/F11. It is an observation build: it does not
create sessions, does not call any recovered method, and does not modify game
state, so it is safe to leave loaded while you reproduce a host/join attempt.

## What is still unknown

* Which code path *should* answer the `"snuSocket"` lookup. The object at
  `[owner+0x1878]` is built at runtime and its vtable slot `+0x80` is called
  with a name + a default (`r8d = 0`).

  **Correction / caveat (from `tools/registry.py`):** slot `+0x80` is not a
  module locator. It is used 564 times across the binary with ordinary
  reflection/property names (`m_Looping`, `m_KeepAlive`, `m_IsVocal`), which
  makes `0x42FB75` far more likely to be a **name-keyed config/property
  lookup** (`Get(name, default)` on the object at `this+0x1878`) than a plugin
  service request. `"snuSocket"` would then be a *config section key*, and the
  transport still has to exist somewhere the config points at. Do not build a
  provider around the “service locator” reading until `0x42FAEA` is fully
  disassembled and the vtable at `[this+0x1878]` is typed.

  Related: the net UI still contains GameSpy label keys (`net.IsSignedOnGSpy`,
  `netui.fail`, `net.lostConnection`), so GameSpy survives as localisation and
  flow naming even though the backend is gone.
* The leaf (derived) `NetSession` vtable. `0x1C82F88` is only the base that the
  destructor restores; the derived table is assembled at runtime and is not in
  `.rdata`.
* The `snu*` message factory registration function. The names are present as
  pointer tables, but the walker is reached through the registry as well.
* Whether the surviving message layer can be driven without the platform's
  connection tasks. That is the first thing the F10/F11 logs should answer.

## Reproducing this recon

```
python tools/pe_recon.py "E:/Red Dead Redemption/RDR.exe" --json recon/rdr_recon.json --md recon/rdr_recon.md
python tools/cluster.py "E:/Red Dead Redemption/RDR.exe" --names snu --names NetSession \
    --names NetObjectManager --names NetSesssionLayout --names NetPlayer --names Replication \
    --out recon/cluster_snu.md
python tools/msg_factory.py "E:/Red Dead Redemption/RDR.exe" --names snuMsgGroupJoin \
    --names snuConnectionQosMessage --names NetObjectManager:: --out recon/msg_factory.md
python tools/disasm_xref.py "E:/Red Dead Redemption/RDR.exe" --find snuSocket --find NetSession
python tools/disasm_xref.py "E:/Red Dead Redemption/RDR.exe" --vtable 0x1c82f88
python tools/callers.py "E:/Red Dead Redemption/RDR.exe" --from 0x49f520 --depth 3
```

Generated artifacts: `recon/rdr_recon.json`, `recon/rdr_recon.md`,
`recon/cluster_snu.md`, `recon/msg_factory.md`, `recon/net_natives.md`.
