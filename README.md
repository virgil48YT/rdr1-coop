# RDR1 Co-op (experimental)

Two-player co-op for **Red Dead Redemption 1 PC, build `1.0.42.49788435`**, built on ScriptHookRDR.

Play Story Mode with a friend on a LAN or private VPN. Each PC runs its own
save and renders the other player. Mission progress stays local.

**Protocol v8 requires matching builds of both plugins and the relay.** Upgrade all
three together. Older builds will time out. Back up your saves before testing.

## Quick start

1. Install ScriptHookRDR and put `RDRCoop.asi` in the game's `plugins` directory on both PCs.
2. Run `RDRCoopServer.exe --host 0.0.0.0` on one PC. Allow UDP 27015 on the private network.
3. Load a save on both PCs. Press **F9**, enter the relay PC's LAN or VPN IPv4 address
   on both clients, then select **Join server**. The first player controls time and weather.
4. Use **F9** to edit your name and **/** for chat. To test alone, start
   `RDRCoopServer.exe --solo 127.0.0.1` instead and join `127.0.0.1`.

## Multiplayer controls and sync

During a co-op session, **Esc** opens the co-op panel while the world keeps running.
Closing the panel restores player control. Disconnect before using the Story Mode
pause menu. Time continues while editing a message.

Use this build on both PCs and restart the relay to pick up the timing changes.
The host filters both players and the remote mount out of NPC scans so the
guest does not see their own character mirrored back. NPC sync suppresses new
ambient spawns while receiving host updates and leaves existing actors intact.
Pre-existing local NPCs may still differ between PCs.

## Connection quality

The F9 panel shows the target playback buffer and estimated packet timing jitter.
On a steady link the buffer covers one and a half snapshots (51 ms). It grows up to 170 ms as
arrival times vary. Jitter measures variation in snapshot timing, not round-trip ping.

Each snapshot packet includes up to two earlier samples. Events, chat, doors and NPC
hits have independent ordering queues. A missing message can be retried without
blocking other queues. After six attempts the sender stops retrying. The receiver
skips unresolved gaps after 720 ms or when its 64-message queue fills.

When a partner disconnects or changes endpoints, the relay advances the remaining
player's stream counter. Old packets cannot overwrite the new partner's state.
Names refresh every two seconds so late joiners can see them.

## Replication

* **ped variation sync** — the peer's real model and variation travel on the wire, so any
  ped the build can stream is replicated, not just the ten entries in the picker. An outfit
  change is a variation write, not a respawn: the actor, blip and weapon survive it.
* **task sync** — posture (crouch), drawn/holstered weapon and sprint state are replicated and
  drive the matching engine tasks (`TASK_CROUCH`, `TASK_DRAW_HOLSTER_WEAPON`) on the replica,
  with gait clamped while crouched.
* **replica AI suppression** — perception and weapon/flee reactions are disabled, spawned tasks are
  cleared, and an indefinite stand-still task holds the remote actor when it has no replicated
  movement; locomotion still uses scripted movement tasks.
* **host world state** — the first joined player publishes the engine clock and weather once a
  second; the joiner is pulled onto them (`SET_TIME_OF_DAY` only when more than two minutes off,
  `SET_WEATHER` on change). The games still simulate ambient populations independently.
* **toggleable door deltas** — nearby doors are sampled by world-position probes; only observed
  lock/open changes are sent, with repeated UDP delivery and local echo suppression. Disabled by
  default; add `[Sync]` / `Doors=1` to `<game>/RDRCoop.ini` to enable.
* **toggleable NPC snapshots** — the first connected player is assigned world authority and
  publishes nearby actors enumerated by `worldGetAllActors` every 200 ms (55 m interest radius,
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

Replication defaults: 34 ms send interval (~29.4 Hz), 51 to 170 ms target delay and a 9 m
threshold for resetting motion history.

## Limitations

* the remote actor is still driven by script tasks (`MoveTo`) and hard snaps (`Teleport`) for
  discontinuities; animation phase and foot placement never match
* health changes and damage to the remote replica are relayed; hit attribution, limb damage,
  hit reactions and ragdoll control are not yet synchronized
* bounty/wanted state, horse whistling and interactive props are not synchronized;
  no verified bounty-state accessor is available yet
* missions/quests are not synchronised; each game runs its own scripts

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
* Only the separate research probe needs MinHook. To build that probe, run `git clone --depth 1 https://github.com/TsudaKageyu/minhook third_party/minhook`

## Build

```powershell
Expand-Archive -LiteralPath third_party/ScriptHookRDR/ScriptHookRDR-SDK.zip -DestinationPath build/sdk -Force
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 "-DRDR_SDK=$PWD/build/sdk/sdk"
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

The plugin and `RDRCoopServer.exe` are in `build/Release/`. The tests cover simulated packet loss, timing, Winsock loopback, relay, reconnect and solo mode. They do not launch the game.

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
| `F9` | toggle the HUD and access player name settings |
| `/` | open chat |
| `F11` | open the HUD and edit the server IP |
| `F12` | cycle your character |
| `Up` / `Down` / `Tab` | move the selection |
| `Enter` | edit IP / join / use selection |
| `Esc` | cancel editing or toggle the co-op HUD while online. Disconnect for normal pause. |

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
