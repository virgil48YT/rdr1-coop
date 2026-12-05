# RDR1 Co-op (experimental)

Two-player co-op for **Red Dead Redemption 1 PC, build `1.0.42.49788435`**, built on ScriptHookRDR.

Work in progress. It is a Story Mode session where a second player's character is
replicated into your world over UDP — not a hosted gamemode, and not a
replacement for the original multiplayer code.

## Status

Working:

* UDP session over LAN, Radmin/VPN or direct IP — protocol **v6** (`Hello` / `Welcome` /
  `Spawn` / `State` / `Event` / `Heartbeat` / `World` / `Door` / `Npc`). Both players must run the same build.
* **ped variation sync** — the peer's real model and variation travel on the wire, so any
  ped the build can stream is replicated, not just the ten entries in the picker. An outfit
  change is a variation write, not a respawn: the actor, blip and weapon survive it.
* **task sync** — posture (crouch), drawn/holstered weapon and sprint state are replicated and
  drive the matching engine tasks (`TASK_CROUCH`, `TASK_DRAW_HOLSTER_WEAPON`) on the replica,
  with gait clamped while crouched.
* **batched snapshots** — every datagram carries the previous two snapshots (~30 Hz), so a lost
  packet leaves no hole in the interpolation window.
* **steady sender clock and relay** — sender ticks follow monotonic elapsed time, the client drains
  UDP input each frame, and the relay forwards state datagrams immediately without a queue or
  server-side send cadence.
* **playout clock** — the replica renders on the sender's own fixed-rate tick, about 133 ms behind,
  instead of on "time since the last packet arrived". Arrival jitter was what the old teleport
  threshold existed to hide; snapping is now reserved for real discontinuities.
* **replica AI suppression** — perception and weapon/flee reactions are disabled, spawned tasks are
  cleared, and an indefinite stand-still task holds the remote actor when it has no replicated
  movement; locomotion still uses scripted movement tasks.
* **host world state** — the first joined player publishes the engine clock and weather once a
  second; the joiner is pulled onto them (`SET_TIME_OF_DAY` only when more than ten minutes off,
  `SET_WEATHER` on change). Both games then run the same deterministic population schedule, so
  ambient peds, shop hours and patrols line up without any actor being streamed.
* **toggleable door deltas** — nearby doors are sampled by world-position probes; only observed
  lock/open changes are sent, with repeated UDP delivery and local echo suppression. Disabled by
  default; add `[Sync]` / `Doors=1` to `<game>/RDRCoop.ini` to enable.
* **toggleable NPC snapshots** — the first connected player is assigned world authority and
  publishes nearby actors enumerated by `worldGetAllActors` every 400 ms (55 m interest radius,
  at most 24 actors). The peer creates AI-suppressed replicas and interpolates their poses.
  Disabled by default; enable with `Npcs=1` in the same `[Sync]` section.
* **toggleable prop deltas** — the world authority scans a 55 m volume every 500 ms and sends
  only moved props (up to 24 per scan); the peer matches them by model and original world
  position, then interpolates their transform. This requires the same world props to be streamed
  on both clients; it does not spawn missing objects. Disabled by default; enable with `Props=1`.
* **reliable events** — shots, death, normalized health and damage updates are resent every 120 ms
  until acknowledged in the peer's next snapshot (at most 6 attempts).
* position, heading, gait, aim, weapon, frozen state, name tags, friend blips, HUD
* character selection on both sides (John, Jack, Bonnie, Landon, Irish, Uncle, outfits)
* mounted state, horse archetype, interpolated horse pose/velocity and rider attachment
* headless relay server with transfer stats:
  `RDRCoopServer --host [bind-ipv4]` (defaults to all interfaces),
  `--solo 127.0.0.1` (test partner), `--self-test`

Replication defaults: 34 ms send interval (~29.4 Hz), 133 ms playout delay, 125 ms maximum
extrapolation, and a 9 m hard-snap threshold.

Rough:

* the remote actor is still driven by script tasks (`MoveTo`) and hard snaps (`Teleport`) for
  discontinuities; animation phase and foot placement never match
* health changes and damage to the remote replica are relayed; hit attribution, limb damage,
  hit reactions and ragdoll control are not yet synchronized
* bounty/wanted state, horse whistling and interactive props are not synchronized;
  no verified bounty-state accessor is available yet
* missions/quests are not synchronised; both players share one world state

Parked research: [`recon/RAGE_NET_SALVAGE.md`](recon/RAGE_NET_SALVAGE.md) maps the
RAGE networking code that still ships inside `RDR.exe` (`snuSocket`, `NetSession`,
`RdR2NetClient`, `NetObjectManager`, the `snu*` message classes, 154 live `NET_*`
native hashes) and why it cannot be driven yet: the binary imports no socket
library at all, so the transport provider is genuinely absent.

## Requirements

* Red Dead Redemption 1 PC, build `1.0.42.49788435` (checked at load; other builds are refused)
* [ScriptHookRDR SDK](https://github.com/youneedsomemilk/RDR1-Example-Script) — included as
  `third_party/ScriptHookRDR/ScriptHookRDR-SDK.zip`; the archive contains its headers and library
* MSVC 2022 (x64) and CMake 3.20+
* MinHook (vendored upstream, not included): `git clone --depth 1 https://github.com/TsudaKageyu/minhook third_party/minhook`

## Build

```powershell
Expand-Archive -LiteralPath third_party/ScriptHookRDR/ScriptHookRDR-SDK.zip -DestinationPath build/sdk -Force
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DRDR_SDK=build/sdk/sdk
cmake --build build --config Release
```

Output: `build/Release/RDRCoop.asi`. Copy it to `<game>/plugins/`.

The Windows x64 build, UDP tests and GitHub Release are automated by
`.github/workflows/build-release.yml`, which runs only when manually dispatched from Actions.
Dispatching on a version tag publishes that tag; dispatching on a branch publishes a
`build-<short-sha>` release. C/C++ compilation uses `sccache` with the GitHub Actions cache so
unchanged compiler outputs can be reused on later runs.

The research probe is a separate project:

```bash
cmake -S probe -B probe/build -G "Visual Studio 17 2022" -A x64 -DRDR_SDK=/path/to/ScriptHook-example
cmake --build probe/build --config Release
```

## Play

1. Put `RDRCoop.asi` in `<game>/plugins/`, start the game, load a save.
2. Start the relay on one machine, either interactively or headless:

   ```bash
   RDRCoopServer --host 0.0.0.0          # multiplayer, listen on LAN/Radmin interfaces
   RDRCoopServer --solo 127.0.0.1         # one game, synthetic test partner
   RDRCoopServer --self-test              # relay + solo loopback checks
   ```

3. Both players open the HUD and enter the server PC's LAN/Radmin IPv4 address, then Join.
   Allow inbound UDP port `27015` through the server PC's firewall. `0.0.0.0` is a server
   bind address, not the address clients should enter; this setup supports LAN/Radmin VPN peers.

Controls:

| key | action |
|---|---|
| `F9` | toggle the HUD |
| `F11` | open the HUD and edit the server IP |
| `F12` | cycle your character |
| `Up` / `Down` / `Tab` | move the selection |
| `Enter` | edit IP / join / use selection |
| `Esc` | cancel IP editing or close the HUD |

While the HUD is visible, keyboard and mouse input are reserved and player control is disabled
so game binds do not also fire; the previous controllable state is restored when hidden. Press
`F9` to hide the HUD and restore normal gameplay input.

Logs go to `<game>/RDRCoop.log`.

Optional runtime settings are read from `<game>/RDRCoop.ini` at plugin startup. Door sync is
disabled by default; add:

```ini
[Sync]
Doors=1
Npcs=1
Props=1
```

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
