# RDR1 Co-op (experimental)

Two-player co-op for **Red Dead Redemption 1 PC, build `1.0.42.49788435`**, built on ScriptHookRDR.

Play Story Mode with a friend on a LAN or private VPN. Each PC runs its own
save and renders the other player. Mission progress stays local.

**Protocol v11 requires matching builds of both plugins and the relay.** Upgrade all
three together. Older builds will time out. Back up your saves before testing.

## Quick start

1. Install ScriptHookRDR and put `RDRCoop.asi` in the game's `plugins` directory on both PCs.
2. Run `RDRCoopServer.exe --host 0.0.0.0` on one PC. Allow UDP 27015 on the private network.
3. Load a save on both PCs. Press **F9**, enter the relay PC's LAN or VPN IPv4 address
   on both clients, then select **Join server**. The first player controls time and weather.
4. Use **F9** to edit your name and **/** for chat. To test alone, start
   `RDRCoopServer.exe --solo 127.0.0.1` instead and join `127.0.0.1`.

## What v11 synchronizes

**F9** opens and closes the panel. **Esc** dismisses the panel, chat or editor.
With those closed, Esc opens the Story Mode menu. While connected, the plugin
requests that simulation continue during the native menu. It blocks gameplay
controls while the menu is visible and releases its own lock on exit.
You can still take damage in the menu. Offline pause behavior is unchanged.

The first player to join the relay controls the nearby world. Both plugins and
the relay must run v11. Check the version on the F9 panel. Older packets are
discarded, so mixed versions can look like a connection timeout.

| Feature | Behavior |
|---|---|
| Players | Each PC publishes its player every 34 ms. The receiver interpolates position, facing and aim, checks velocity against position changes, and adjusts speed separately from navigation. Straight runs reuse the existing task until the destination gets close. Turns and stops can interrupt it. |
| Mounts | The rider sends current horse identity, health, pose and a new revision for each ride. Either side can report damage or a fall. The rider checks the ride ID before applying it. A guest riding a streamed host horse sends its roster ID so the host can reuse it. |
| Names | The tag uses the animated head bone, recent screen visibility and a camera obstruction check. The map blip remains available if a tag is hidden. |
| Actions | Crouch, sprint, draw, holster, intoxication and selected action nodes are replayed. Reload state suppresses conflicting tasks. |
| Falls | Either client can report an observed fall. The other side requests a stagger-and-fall action on eligible living, unmounted humans. A cooldown prevents bouncing the same reaction back. |
| Gunfire | The game reports shooting and ammo changes. The plugin sends the target point and source identity, then schedules a short shooting task. NPC direction is estimated from the actor axis. |
| NPCs | The host selects up to 48 streamed actors within 85 m of either player, prioritizing nearby and active actors. It refreshes the list roughly every 100 ms. Health, death, draw state, weapon, crouch, intoxication and falls travel with motion. NPC riders use the horse from the host roster. The horse drives movement while mounted. Guest hits are checked against recent host actors. |
| Doors | Local changes travel both ways. The host refreshes observed door states every three seconds to repair missed changes. |
| Props | Up to 24 moved objects within the host's 55 m query volume are sampled every 250 ms. The guest matches existing movable props by model and original location. Fixed props are skipped. |
| World | Host time and weather are refreshed once a second. Clock drift above two in-game minutes triggers a correction. |

### Avoiding duplicates

The host excludes the local player, the other player's replica and the remote
mount from its NPC scan. The guest removes replicas after two consecutive
omissions from the host list or an extended timeout. When the host list takes
over, the guest suppresses ambient spawning and asks the game to remove
eligible ambient actors if the guest is on foot. Disconnecting restores
ambient spawning. Story actors and entities outside the stream can differ.

### Connection quality

The F9 panel reports target playback delay and snapshot timing jitter. A
steady link targets 51 ms of buffering. Delay adapts up to 170 ms and motion
can coast for up to 42.5 ms across a gap. These readings do not measure ping.

Each player packet includes up to two previous poses. Health and reactions,
chat, door updates and NPC hits use separate ordered queues. Shots use a
64-entry receipt bitmap so a late shot cannot block a newer one. The sender
retries unacknowledged messages at 120 ms intervals, up to six attempts.
The receiver drops stale shots and skips unresolved ordered gaps after
720 ms or when a 64-message queue fills.

## Limits

The plugin gives the engine time to eject a rider after a horse dies. If it
doesn't, the plugin requests a dismount and a stagger. Menu behavior depends
on ScriptHook continuing to call the plugin during the active pause scene.

This is experimental free roam. Both games run local scripts, navigation,
collision, animation and physics. The same task can produce different foot
placement, impacts or falls. A shot event carries a target, not a recorded
projectile path. Arbitrary animation clips, exact reload timing, ragdoll bones,
mission progress, wanted levels and bounty are not mirrored. Clock and
weather synchronization cannot make two independent saves identical.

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
| `Esc` | close co-op UI or use the native menu when co-op UI is closed |

Logs go to `<game>/RDRCoop.log`. During on-foot replication the plugin records
position error, vertical error, speed and actor visibility every five seconds.

The following channels default to on. To disable one, change its value to
`0` in `<game>/RDRCoop.ini` and restart the game. Use the same settings on both PCs.

```ini
[Sync]
Doors=1
Npcs=1
Props=1
```

## Two-PC check

1. Join with matching v11 builds. Verify that only one partner and one friend blip appear.
2. Run, turn and stop beside a landmark. Compare the final position and the playback error in the log.
3. Open the native menu beside a moving partner. Check that the partner keeps moving,
   the menu takes input and the local character stays under menu control. Close the
   menu and verify walking and aiming. Repeat with the map and controller. Check
   the native menu entries in RDRCoop.log if movement stays locked.
4. Move behind a building and crouch. The tag should disappear when obstructed and follow the head when visible.
5. Check falls in both directions. Look for one reaction and a clean return to movement.
6. Test partial horse damage and a fatal hit with each player as rider. Check for
   one horse, a fall on both PCs and no remount. Repeat with a borrowed host horse
   and verify a quick switch to a different horse rejects late hits.
7. Approach a mounted NPC from both PCs. Check that the rider sits on one horse,
   then follows the host dismount. Check intoxication and recovery on a player.
8. Move a loose crate near a fixed object and check that only the crate moves.
9. Reconnect in a populated area. Check that the host list converges, including after leaving the area.

## Layout

```
src/     the .asi (rdr_coop.cpp) plus the UDP/wire/motion/session headers
probe/   RDRNetProbe.asi - MinHook probe for the remnant RAGE netcode (read-only)
tools/   PE/RTTI/xref reconnaissance and disassembly helpers (Python + capstone)
recon/   generated maps: RVA tables, vtable slots, native hashes, caller graphs
```

## Tooling

With a local PC multiplayer devkit, run
`python tools/check_devkit.py "path/to/rdr1_mp_devkit"` to compare plugin argument
counts with the extracted script corpus. The checker only reads local files.
See [native checks](recon/verified_sync_natives.md) for the v11 findings.

The executable analysis scripts analyse a local `RDR.exe` and regenerate everything in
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
