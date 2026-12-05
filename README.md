# RDR1 Co-op (experimental)

Two-player co-op for **Red Dead Redemption 1 PC, build `1.0.42.49788435`**, built on ScriptHookRDR.

Work in progress. It is a Story Mode session where a second player's character is
replicated into your world over UDP — not a hosted gamemode, and not a
replacement for the original multiplayer code.

## Status

Working:

* UDP session over LAN, Radmin/VPN or direct IP (`Hello` / `Welcome` / `State`)
* remote character replication: position, heading, gait, aim, weapon, frozen state
* character selection on both sides (John, Jack, Bonnie, Landon, Irish, Uncle, outfits)
* name tags, friend blips, HUD

Rough:

* the remote actor is driven by script natives (`MoveTo`, `Teleport`), so movement
  will never match native replication smoothness; teleport correction is limited
  to genuine discontinuities (9 m+) and logged
* outfits the build cannot express are clamped instead of retried forever
  (e.g. John Marston reads back model 172)
* missions/quests are not synchronised; both players share one world state

Parked research: [`recon/RAGE_NET_SALVAGE.md`](recon/RAGE_NET_SALVAGE.md) maps the
RAGE networking code that still ships inside `RDR.exe` (`snuSocket`, `NetSession`,
`RdR2NetClient`, `NetObjectManager`, the `snu*` message classes, 154 live `NET_*`
native hashes) and why it cannot be driven yet: the binary imports no socket
library at all, so the transport provider is genuinely absent.

## Requirements

* Red Dead Redemption 1 PC, build `1.0.42.49788435` (checked at load; other builds are refused)
* ScriptHookRDR SDK — **not included**; set `RDR_SDK` to its root directory
  containing `inc/` and `lib/ScriptHookRDR.lib`
* MSVC 2022 (x64) and CMake 3.20+
* MinHook (vendored upstream, not included): `git clone --depth 1 https://github.com/TsudaKageyu/minhook third_party/minhook`

## Build

```bash
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DRDR_SDK=/path/to/ScriptHook-example
cmake --build build --config Release
```

Output: `build/Release/RDRCoop.asi`. Copy it to `<game>/plugins/`.

GitHub Actions builds the plugin, server, and UDP test on pushes to `main`.
Pushing a `v*` tag publishes a release under that tag; `workflow_dispatch` builds
the selected ref and publishes a `build-<short-sha>` release. The release assets
include `RDRCoop.asi` and `RDRCoopServer.exe`; `coop_udp_test.exe` is run as a CI
gate. Configure repository variables `RDR_SDK_REPOSITORY` (`owner/repo`) and
`RDR_SDK_REF` (full commit SHA); for a private SDK repository, also set the
`RDR_SDK_TOKEN` secret. The checked-out SDK repository may contain the SDK files
directly or the provided SDK zip archive. The networking send interval, playout
delay, and maximum extrapolation are configured in `src/coop_live.hpp`.

The research probe is a separate project:

```bash
cmake -S probe -B probe/build -G "Visual Studio 17 2022" -A x64 -DRDR_SDK=/path/to/ScriptHook-example
cmake --build probe/build --config Release
```

## Play

1. Put `RDRCoop.asi` in `<game>/plugins/`, start the game, load a save.
2. One player hosts (`Host-RDRCoop.bat` is a convenience wrapper for the relay server
   if you use one; direct peer-to-peer only needs the IP).
3. Both players open the HUD and set the other's IP.

Controls:

| key | action |
|---|---|
| `F9` | toggle the HUD |
| `F11` | open the HUD and edit the server IP |
| `F12` | cycle your character |
| `Up` / `Down` / `Tab` | move the selection |
| `Enter` | edit IP / join / use selection |
| `Esc` | cancel IP editing |

Logs go to `<game>/RDRCoop.log`.

## Layout

```
src/     the .asi (rdr_coop.cpp) plus the UDP/wire/motion/session headers
probe/   RDRNetProbe.asi - MinHook probe for the remnant RAGE netcode (read-only)
tools/   PE/RTTI/xref reconnaissance and disassembly helpers (Python + capstone)
recon/   generated maps: RVA tables, vtable slots, native hashes, caller graphs
```

## Tooling

The `tools/` scripts analyse a local `RDR.exe` and regenerate everything in
`recon/`. They require `python` and `capstone`:

```bash
python tools/pe_recon.py "path/to/RDR.exe" --json recon/rdr_recon.json --md recon/rdr_recon.md
python tools/cluster.py  "path/to/RDR.exe" --names snu --names NetSession --out recon/cluster_snu.md
python tools/disasm_xref.py "path/to/RDR.exe" --find snuSocket --find NetSession
```

## Disclaimer

* No game code, assets, `RDR.exe` or ScriptHookRDR binaries are distributed here.
  Addresses in `recon/` are facts about a specific retail build, published for
  interoperability and research.
* Single-player only. Do not use this to join or interfere with official online services.
* Unofficial; not affiliated with or endorsed by Rockstar Games or Take-Two.
* Use at your own risk. Back up your saves.

## License

MIT for the code in this repository — see [`LICENSE`](LICENSE).
ScriptHookRDR, MinHook and the game itself are covered by their own terms.
