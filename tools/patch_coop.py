#!/usr/bin/env python3
"""
Apply the co-op replica fixes to outputs/rdr_coop.cpp.

The source lives outside this workspace root, so the edits are applied here
with exact-match replacements that assert a single occurrence each. Re-running
is a no-op: an already-applied edit is reported and skipped.

Usage: python tools/patch_coop.py [--check]
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

TARGET = Path(__file__).resolve().parents[3] / "outputs" / "rdr_coop.cpp"

EDITS: list[tuple[str, str, str]] = [
    (
        "respawn backoff on stale actor",
        """        if (actor_ && (!valid(actor_) || actor_ == local || native<BOOL>(N::IsPlayer, actor_))) {
            removeBlip();
            actor_ = 0;
            current_ = NoCharacter;
        }
        const float heading = 2.f * std::atan2(pose.rotation[1], pose.rotation[3]) / Rad;
        const bool solo = (pose.flags & TestPartner) != 0;
        if (!actor_ || current_ != state.character) {""",
        """        if (actor_ && (!valid(actor_) || actor_ == local || native<BOOL>(N::IsPlayer, actor_))) {
            log(path, "Replica actor %d went stale (valid %d, local %d); respawning in 600 ms", actor_,
                valid(actor_) ? 1 : 0, local);
            removeBlip();
            actor_ = 0;
            current_ = NoCharacter;
            respawnAt_ = now + 600;
        }
        const float heading = 2.f * std::atan2(pose.rotation[1], pose.rotation[3]) / Rad;
        const bool solo = (pose.flags & TestPartner) != 0;
        // Without this the spawn path re-runs on the next frame and every
        // attempt leaks a handle before the previous one is destroyed.
        if (!actor_ && now < respawnAt_) return;
        if (!actor_ || current_ != state.character) {""",
    ),
    (
        "throttled replica diagnostics",
        """        const auto actual = position(actor_);
        if (solo) {""",
        """        if (now >= nextDiag_) {
            nextDiag_ = now + 5000;
            const auto here = position(actor_);
            log(path, "replica handle %d current %u valid %d model %d outfit %d distance %.1f",
                actor_, static_cast<unsigned>(current_), valid(actor_) ? 1 : 0,
                native<int>(N::ActorEnum, actor_), native<int>(N::ActorVariation, actor_),
                finite(here) ? std::sqrt(distanceSquared(here, localPos)) : -1.f);
        }
        const auto actual = position(actor_);
        if (solo) {""",
    ),
    (
        "accept clamped variation instead of destroy/retry loop",
        """        if (outfit(spawned, choice.model) != choice.outfit)
            native<void>(N::SetVariation, spawned, choice.outfit);
        if (characterOf(spawned) != index) {
            log(path, "Remote variation rejected for %s. Readback model %d outfit %d", choice.name,
                native<int>(N::ActorEnum, spawned), outfit(spawned, choice.model));
            native<void>(N::DestroyActor, spawned);
            retry_ = now + 2000;
            return false;
        }
        clearActor();""",
        """        // Variation is best effort. Destroying the actor and retrying because
        // the outfit did not read back exactly turned into an endless
        // spawn/destroy loop for outfits this build cannot express (John
        // Marston reads back model 172). Keep the actor and report once.
        if (outfit(spawned, choice.model) != choice.outfit)
            native<void>(N::SetVariation, spawned, choice.outfit);
        const int actualModel = native<int>(N::ActorEnum, spawned);
        const int actualOutfit = outfit(spawned, choice.model);
        if ((actualModel != choice.model || actualOutfit != choice.outfit) && reported_ != index) {
            reported_ = index;
            log(path, "Remote %s clamped to model %d outfit %d (asked %d / %d); keeping actor",
                choice.name, actualModel, actualOutfit, choice.model, choice.outfit);
        }
        clearActor();""",
    ),
    (
        "clear backoff and arm diagnostics on successful spawn",
        """        log(path, "Spawned %s (%d / %d) as handle %d, blip %d", choice.name,
            choice.model, choice.outfit, actor_, blip_);
        return true;""",
        """        respawnAt_ = 0;
        nextDiag_ = now + 5000;
        log(path, "Spawned %s (%d / %d) as handle %d, blip %d", choice.name,
            choice.model, choice.outfit, actor_, blip_);
        return true;""",
    ),
    (
        "stop teleport-correcting small interpolation error",
        """        const bool moves = speed > 0.30f && !frozen && !aims;
        const float tolerance = moves ? 0.52f : 0.035f;
        if (!finite(actual) || distanceSquared(actual, dst) > tolerance * tolerance) {
            NativeVector destination(dst);
            native<void>(N::Teleport, actor_, destination.data(), FALSE, FALSE, FALSE);
        }
        if ((moving_ && !moves) || (aiming_ && !aims))
            native<void>(N::ClearTask, actor_);
        if (moves && (!moving_ || now >= nextMove_)) {
            NativeVector destination({dst.x + vx * 0.26f, dst.y, dst.z + vz * 0.26f});
            const int gait = speed > 3.8f ? 3 : speed > 1.65f ? 2 : 1;
            native<void>(N::MoveTo, actor_, destination.data(), gait);
            nextMove_ = now + 140;
        }
        moving_ = moves;""",
        """        const bool moves = speed > 0.30f && !frozen && !aims;
        // Teleport is a discontinuity primitive, not a correction primitive.
        // Correcting at 0.52 m (moving) / 0.035 m (idle) snapped on almost
        // every interpolated frame, which is the constant teleporting the
        // playtest showed. Only real gaps snap; small error is left to the
        // gait-driven MoveTo below (or to the next interpolated sample).
        constexpr float SnapDistance = 3.0f;
        constexpr float DriftDistance = 0.45f;
        const float errorSquared = finite(actual) ? distanceSquared(actual, dst) : 1e9f;
        const bool snapped = errorSquared > SnapDistance * SnapDistance;
        if (snapped) {
            NativeVector destination(dst);
            native<void>(N::Teleport, actor_, destination.data(), FALSE, FALSE, FALSE);
            if (now >= nextSnapLog_) {
                nextSnapLog_ = now + 3000;
                log(path, "replica snapped %.1f m (moves %d, speed %.2f)", std::sqrt(errorSquared),
                    moves ? 1 : 0, speed);
            }
        }
        if ((moving_ && !moves) || (aiming_ && !aims))
            native<void>(N::ClearTask, actor_);
        if (moves && (!moving_ || now >= nextMove_)) {
            NativeVector destination({dst.x + vx * 0.26f, dst.y, dst.z + vz * 0.26f});
            const int gait = speed > 3.8f ? 3 : speed > 1.65f ? 2 : 1;
            native<void>(N::MoveTo, actor_, destination.data(), gait);
            nextMove_ = now + 140;
        } else if (!snapped && !moves && !aims && now >= nextMove_ &&
                   errorSquared > DriftDistance * DriftDistance) {
            // Close a standing gap by walking the last metre instead of snapping.
            NativeVector destination(dst);
            native<void>(N::MoveTo, actor_, destination.data(), 1);
            nextMove_ = now + 200;
        }
        moving_ = moves;""",
    ),
    (
        "new replica state fields",
        """    u16 current_{NoCharacter}, pending_{NoCharacter};
    i16 weapon_{NoWeapon};
    bool alternate_{}, aiming_{}, gold_{}, moving_{};
    float lastHeading_{NAN};
    u64 requestAt_{}, retry_{}, nextAim_{}, nextEquip_{}, nextMove_{};""",
        """    u16 current_{NoCharacter}, pending_{NoCharacter};
    u16 reported_{NoCharacter};  // last character whose clamped variation was logged
    i16 weapon_{NoWeapon};
    bool alternate_{}, aiming_{}, gold_{}, moving_{};
    float lastHeading_{NAN};
    u64 requestAt_{}, retry_{}, nextAim_{}, nextEquip_{}, nextMove_{};
    u64 respawnAt_{}, nextDiag_{}, nextSnapLog_{};""",
    ),
]


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true", help="report without writing")
    args = ap.parse_args()

    if not TARGET.exists():
        print(f"missing {TARGET}")
        return 2
    text = TARGET.read_text(encoding="utf-8", errors="surrogateescape")
    original = text
    applied = skipped = 0

    for name, old, new in EDITS:
        old_count = text.count(old)
        new_count = text.count(new)
        # Check the NEW text first: several edits embed their old text, so an
        # old-first guard would re-apply them and duplicate the block.
        if new_count >= 1:
            print(f"SKIP   {name} (already applied)")
            skipped += 1
        elif old_count == 1:
            text = text.replace(old, new, 1)
            print(f"APPLY  {name}")
            applied += 1
        else:
            print(f"FAIL   {name}: old={old_count} new={new_count} occurrences")
            return 1

    if args.check:
        print(f"would apply {applied}, skip {skipped}")
        return 0
    if text == original:
        print("no changes")
        return 0
    TARGET.write_text(text, encoding="utf-8", errors="surrogateescape")
    print(f"applied {applied}, skipped {skipped} -> {TARGET}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
