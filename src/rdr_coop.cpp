#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <main.h>
#include <types.h>
#include <enums.h>

#include "coop_replication.hpp"
#include "rdr_native_vector.hpp"
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <numbers>
#include <atomic>
#include <mutex>
#include <string>
#include <type_traits>
#include <string_view>
#include <unordered_map>
#include <vector>
#include <winver.h>

namespace {
using namespace coop;
using namespace coop::live;
constexpr float Rad = std::numbers::pi_v<float> / 180.f;
constexpr int FriendBlip = 325;
constexpr float HudTitleSize = 0.032f;
constexpr float HudBodySize = 0.022f;
constexpr float NameTagSize = 0.024f;
constexpr u64 StreamTimeout = 4000;

template<class Result, class... Arg>
Result native(UINT64 hash, Arg... args) {
    static_assert((std::is_trivially_copyable_v<Arg> && ...));
    static_assert(((sizeof(Arg) <= sizeof(UINT64)) && ...));
    nativeInit(hash);
    const auto push = [](auto arg) {
        UINT64 slot{};
        std::memcpy(&slot, &arg, sizeof(arg));
        nativePush64(slot);
    };
    (push(args), ...);
    const auto* result = nativeCall();
    if constexpr (!std::is_void_v<Result>) {
        static_assert(std::is_trivially_copyable_v<Result> && sizeof(Result) <= sizeof(UINT64));
        Result value{};
        if (result) std::memcpy(&value, result, sizeof(value));
        return value;
    }
}

namespace N {
constexpr UINT64 PlayerActor = 0xE8CFDD53;
constexpr UINT64 ActorValid = 0xBA6C3E92, IsPlayer = 0xB27E91E7;
constexpr UINT64 ActorEnum = 0x0B28E9EC, ActorEnumName = 0x990614C1;
constexpr UINT64 ActorVariation = 0xB54567B9, SetVariation = 0x7AB17813;
constexpr UINT64 SwitchPlayer = 0x95FBA0B0, RequestActor = 0xB0A79FEE, ActorLoaded = 0x7DF72579;
constexpr UINT64 CreateLayout = 0x6CA53214, CreateActor = 0x8D67F397, DestroyActor = 0x8BD21869;
constexpr UINT64 DestroyLayout = 0xC1756F39, ObjectValid = 0xD7E7187B;
constexpr UINT64 Position = 0x99BD9D6F, Velocity = 0xAD6AF65C, Heading = 0x42DE39F0;
constexpr UINT64 SetHeading = 0xECE8520B, Teleport = 0x2D54B916;
constexpr UINT64 IsFrozen = 0x9C12BD5A, SetFrozen = 0x13E6B5EE;
constexpr UINT64 Invulnerable = 0xE38EF526, AllowBump = 0xC52B5F18;
constexpr UINT64 GroundIntersection = 0x6AD8EEAF, SetDrawActor = 0xE6644CE5;
constexpr UINT64 Camera = 0x6B7677BF, CameraDirection = 0xBBD1078A, CameraPosition = 0x4A65F0B7;
constexpr UINT64 UsingMouse = 0xFB46B5D6, RightMouse = 0x5598C970;
constexpr UINT64 PadIndex = 0x524F6981, ButtonDown = 0xC3297B50;
constexpr UINT64 AimAt = 0xAD3729AD, ClearTask = 0x16876A25, MoveTo = 0x8C574832;
constexpr UINT64 TaskStandStill = 0x6F80965D, DisablePerception = 0x8BBB7B12;
constexpr UINT64 SetWeaponReactions = 0x003D7C2F, SetWeaponReactionFlee = 0xBAF9D599;
constexpr UINT64 WeaponInHand = 0xA4B2016D, HasWeapon = 0x0D47CFBD;
constexpr UINT64 GiveWeapon = 0x6AA0EAF2, PutWeaponInHand = 0x8F4B473D, RemoveWeapon = 0xCB017277;
constexpr UINT64 IsGold = 0x6DBD1DDB, SetGold = 0xAE44869D;
constexpr UINT64 AddBlip = 0xEFB9362F, BlipValid = 0xDCC10BA9, RemoveBlip = 0xD8C3C1CD;
constexpr UINT64 BonePosition = 0x30516389, CameraProbe = 0x720F2CA7;
constexpr UINT64 BlipName = 0xDC249B12, Project = 0xBB3CDF72;
constexpr UINT64 IsPaused = 0x57246C02, UnpauseGame = 0x0BF2CD82;
constexpr UINT64 CutscenePlaying = 0xA61FA36B;
constexpr UINT64 Horse = 0xDB0D0478, GetRider = 0x88A283E5;
constexpr UINT64 IsDrunk = 0xFF07D58C, SetDrunk = 0x9F57742C;
constexpr UINT64 IsRiding = 0xA6BBE769, GetMount = 0xDD31EC4E;
constexpr UINT64 ActorMountActor = 0xC28242F4, ActorDismountNow = 0x0666B436;
constexpr UINT64 IsCrouching = 0xF6BF4242, IsWeaponDrawn = 0xAB5FB5AC, IsDead = 0x0D798FFE;
constexpr UINT64 IsJumping = 0xDFF96719, IsOnGround = 0x709EC06C;
constexpr UINT64 ActorHealth = 0xF246F15D, ActorMaxHealth = 0xB69A84AF;
constexpr UINT64 SetActorHealth = 0xFA090024;
constexpr UINT64 IsShooting = 0x4B441DC4, ReloadingNow = 0x39C518DB;
constexpr UINT64 IsRagdoll = 0x3918D335, Human = 0x882C84DC, SetAction = 0x5A795F3A;
constexpr UINT64 PlayingAction = 0x7B19DEC6, ShootAt = 0x601C22E3;
constexpr UINT64 Reticle = 0x8AE7281E, Ammo = 0x43DEDFAE, ActorAxis = 0x294A5549;
constexpr UINT64 DrawnActor = 0x085A9CA6, OnScreen = 0x2B8C3258, GameTime = 0x5842B9D1;
constexpr UINT64 SetControl = 0xD17AFCD8, Controllable = 0x9613C2D0;
constexpr UINT64 UiActive = 0xB1FDB70D;
constexpr UINT64 TaskCrouch = 0x616C803C, TaskDrawWeapon = 0xDB5F6B35;
// Intent-driven locomotion: the replica runs the engine's own movement task,
// so its walk cycle is produced by the game instead of reconstructed from
// teleports. TASK_OVERRIDE_SET_MOVESPEED_ABSOLUTE holds its ground speed at the
// peer's while steering corrects position drift.
constexpr UINT64 OverrideSpeed = 0xCE843315, ClearMoveType = 0x9B9C8628;
// Host world state: the engine clock as an opaque Time handle, applied verbatim,
// plus minutes only to decide whether a correction is worth a visible jump.
constexpr UINT64 GetTimeOfDay = 0x4E1DE7A5, SetTimeOfDay = 0xAD03186C;
constexpr UINT64 TimeMinutes = 0x7C3D1193;
constexpr UINT64 GetWeather = 0xEA026ED9, SetWeather = 0x456D7F38;
constexpr UINT64 FindNearestDoor = 0x9CB5372B, DoorValid = 0x7F0F079B;
constexpr UINT64 DoorLocked = 0x19FB9518, DoorOpened = 0x211DD9D2;
constexpr UINT64 DoorOpening = 0x52BB0836, DoorClosed = 0x48659CD7, DoorClosing = 0xCBA9F32C;
constexpr UINT64 SetDoorLock = 0x184924E2;
constexpr UINT64 OpenDoorDirection = 0xAACB4435, SetDoorCurrentSpeed = 0x5BCFC899;
constexpr UINT64 CloseDoor = 0x075B1736, CloseDoorFast = 0xFEEC0767;
constexpr UINT64 EnableAmbientSpawning = 0xA8ADCAEB, ClearAmbient = 0xB09D5B43;
constexpr UINT64 KillActor = 0x8B08ECA2;
constexpr UINT64 CreateVolumeInLayout = 0xA17311E4, IsVolumeValid = 0xBC33CEB5;
constexpr UINT64 DestroyVolume = 0x8CAB944F, CreateObjectSet = 0x921B5F2B;
constexpr UINT64 IsObjectSetValid = 0x552189FD, GetObjectSetSize = 0xE09DE8A0;
constexpr UINT64 GetIndexedObjectInObjectSet = 0x50D39153, DestroyObjectSet = 0x3A71A589;
constexpr UINT64 LocatePhysInsts = 0xC5E372BC, GetObjectModelName = 0x5C4262F9;
constexpr UINT64 GetObjectPosition = 0x31201B4C, GetObjectOrientation = 0x27B7D6D6;
constexpr UINT64 SetObjectPosition = 0xC5D796F8, SetObjectOrientation = 0xC8A4EE74;
constexpr UINT64 GetPropVelocity = 0x5AEA8801, SetPropVelocity = 0x28425D8C;
constexpr UINT64 AsProp = 0xA7E9DA22, PropFixed = 0xBD2FFD8C;
}

std::atomic_bool menuVisibleForInput{true};
std::atomic_bool addressEditingForInput{};
std::atomic_bool textInputForInput{};
std::atomic_bool nativeMenuForInput{};
std::array<std::atomic_bool, 256> consumedMenuKeys{};
HHOOK menuKeyboardHook{};
HHOOK menuMouseHook{};
DWORD menuKeyboardThread{};
HMODULE pluginModule{};

bool valid(Actor actor) { return actor && native<BOOL>(N::ActorValid, actor); }
std::optional<u16> actorHealthPermille(Actor actor) {
    if (!valid(actor)) return {};
    const auto maximum = native<float>(N::ActorMaxHealth, actor);
    const auto health = native<float>(N::ActorHealth, actor);
    if (!std::isfinite(maximum) || maximum <= 0.f || !std::isfinite(health)) return {};
    return static_cast<u16>(std::lround(std::clamp(health / maximum, 0.f, 1.f) * 1000.f));
}

bool setActorHealthPermille(Actor actor, u16 health, bool onlyDecrease) {
    if (!valid(actor) || health > 1000) return false;
    const auto maximum = native<float>(N::ActorMaxHealth, actor);
    const auto current = native<float>(N::ActorHealth, actor);
    if (!std::isfinite(maximum) || maximum <= 0.f || !std::isfinite(current)) return false;
    const auto target = maximum * (static_cast<float>(health) / 1000.f);
    if (onlyDecrease && target >= current) return true;
    native<void>(N::SetActorHealth, actor, target);
    return true;
}

Actor playerActor() {
    // On this PC build the handler reads the local story controller directly.
    // GET_LOCAL_SLOT looks for a network slot, which is absent in Story Mode.
    const auto actor = native<Actor>(N::PlayerActor, 0);
    return valid(actor) ? actor : 0;
}

Vector3 readVector(UINT64 method, int handle) {
    NativeVector buffer;
    native<void>(method, handle, buffer.data());
    return buffer.result();
}

Vector3 position(Actor actor) { return readVector(N::Position, actor); }

bool finite(Vector3 v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

float distanceSquared(Vector3 a, Vector3 b) {
    const auto x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return x*x + y*y + z*z;
}

Vector3 patrolGround(Vector3 target, float nearbyHeight) {
    // The target build takes a position, a ray length, and two vector outputs.
    // Start near the actor's current level so roofs above it cannot win the ray.
    NativeVector start({target.x, nearbyHeight + 0.6f, target.z});
    NativeVector hit, normal;
    if (native<BOOL>(N::GroundIntersection, start.data(), 2.4f, hit.data(), normal.data())) {
        const auto ground = hit.result();
        if (finite(ground) && std::abs(ground.y - nearbyHeight) <= 1.4f)
            target.y = ground.y + 0.04f;
    }
    return target;
}

int outfit(Actor actor, int model) {
    const auto value = native<int>(N::ActorVariation, actor);
    return model != 0 && model != 1 && value < 0 ? 0 : value;
}

u16 characterOf(Actor actor) {
    if (!actor) return NoCharacter;
    const auto model = native<int>(N::ActorEnum, actor);
    const auto variation = outfit(actor, model);
    for (u16 i = 0; i < Characters.size(); ++i)
        if (Characters[i].model == model && Characters[i].outfit == variation) return i;
    return NoCharacter;
}

const char* characterName(u16 id) {
    return id < Characters.size() ? Characters[id].name : "Unlisted outfit";
}

template<class... Args>
void log(const std::filesystem::path& path, const char* format, Args... args) {
    FILE* file{};
    if (_wfopen_s(&file, path.c_str(), L"ab") != 0 || !file) return;
    char line[512]{};
    const int count = sprintf_s(line, format, args...);
    if (count > 0) {
        char entry[600]{};
        const int length = sprintf_s(entry, "[%lu] %s\r\n", GetCurrentProcessId(), line);
        if (length > 0) fwrite(entry, 1, static_cast<std::size_t>(length), file);
    }
    fclose(file);
}

bool correctBuild(const std::filesystem::path& image) {
    DWORD ignored{};
    const auto size = GetFileVersionInfoSizeW(image.c_str(), &ignored);
    if (!size) return false;
    std::vector<std::byte> bytes(size);
    if (!GetFileVersionInfoW(image.c_str(), 0, size, bytes.data())) return false;
    void* value{};
    UINT length{};
    if (!VerQueryValueW(bytes.data(), L"\\", &value, &length) ||
        length < sizeof(VS_FIXEDFILEINFO)) return false;
    const auto& version = *static_cast<const VS_FIXEDFILEINFO*>(value);
    // The full build in the string resource exceeds the fixed field width.
    if (version.dwSignature != 0xFEEF04BD || version.dwFileVersionMS != 0x00010000 ||
        version.dwFileVersionLS != ((42u << 16) | (TargetBuild & 0xffffu))) return false;
    struct Translation { WORD language, codePage; };
    if (!VerQueryValueW(bytes.data(), L"\\VarFileInfo\\Translation", &value, &length)) return false;
    const auto* translations = static_cast<const Translation*>(value);
    const auto count = length / sizeof(Translation);
    for (std::size_t i = 0; i < count; ++i) {
        wchar_t query[64]{};
        swprintf_s(query, L"\\StringFileInfo\\%04x%04x\\FileVersion",
                   translations[i].language, translations[i].codePage);
        constexpr std::wstring_view expected = L"1.0.42.49788435";
        if (!VerQueryValueW(bytes.data(), query, &value, &length) || length < expected.size() + 1)
            continue;
        const auto* text = static_cast<const wchar_t*>(value);
        if (std::wstring_view(text, expected.size()) == expected && text[expected.size()] == L'\0')
            return true;
    }
    return false;
}

constexpr char StaggerFall[] = "/default_character_Main/ReactionProcessing/Injury/MeleeHit/Shoved/StaggerFall";
constexpr char KickAction[] = "default_character_Main/Melee/DoorKick/DoorKick_Wlk/DoorKickHnd";
constexpr char HatAction[] = "default_character_Main/Default/DefaultGait/Idles/StandIdle/Sometimes/CanPlayHatIdle/StreamedHatIdle";

bool falling(Actor actor) {
    return native<BOOL>(N::IsRagdoll, actor) || native<BOOL>(N::PlayingAction, actor, StaggerFall);
}

bool stagger(Actor actor) {
    if (!valid(actor) || !native<BOOL>(N::Human, actor) || native<BOOL>(N::IsDead, actor) ||
        native<BOOL>(N::IsRiding, actor) || falling(actor)) return false;
    native<void>(N::SetAction, actor, StaggerFall);
    return true;
}

bool horseMatches(Actor horse, i16 model) {
    return valid(horse) && !native<BOOL>(N::IsPlayer, horse) && !native<BOOL>(N::Human, horse) &&
           native<int>(N::ActorEnum, horse) == model;
}

Actor riddenBy(Actor actor) {
    return valid(actor) && native<BOOL>(N::IsRiding, actor) ? native<Actor>(N::GetMount, actor) : 0;
}

void killMount(Actor horse) {
    if (!native<BOOL>(N::IsDead, horse)) {
        setActorHealthPermille(horse, 0, true);
        if (!native<BOOL>(N::IsDead, horse)) native<void>(N::KillActor, horse);
    }
}

// Let RDR eject the rider first. Never interrupt a natural ragdoll or pull
// the player off another horse if the old impact arrives late.
struct Ejection {
    Actor rider{}, mount{};
    u64 at{};
    bool dismounted{}, naturalFall{};
    void advance(Actor actor, u64 now) {
        if (!rider) return;
        if (actor != rider || !valid(actor) || now > at + 1000 ||
            native<BOOL>(N::IsDead, actor) || native<BOOL>(N::CutscenePlaying)) {
            rider = 0;
            return;
        }
        const Actor current = riddenBy(actor);
        if (current && current != mount) { rider = 0; return; }
        if (falling(actor)) {
            naturalFall = true;
            if (!current) rider = 0;
            return;
        }
        if (now < at + 180) return;
        if (current) {
            if (!dismounted) native<void>(N::ActorDismountNow, actor);
            dismounted = true;
            return;
        }
        if (!naturalFall) stagger(actor);
        rider = 0;
    }
};

void observeShot(Actor actor, Entity source, ShotDetector& detector, u64 now, UdpSession& network) {
    const bool shooting = native<BOOL>(N::IsShooting, actor) != FALSE;
    if (!shooting) { detector.shooting = false; return; }
    const auto weapon = static_cast<i16>(native<int>(N::WeaponInHand, actor));
    if (weapon < 0 || !knownWeapon(weapon) ||
        !detector.observe(true, weapon, native<float>(N::Ammo, actor, int(weapon)), now)) return;
    auto origin = position(actor);
    if (!finite(origin)) return;
    origin.y += 1.4f;
    Vector3 target{};
    if (!source) target = readVector(N::Reticle, actor);
    if (source || !finite(target) || distanceSquared(target, {}) < 0.01f ||
        distanceSquared(origin, target) > 500.f * 500.f) {
        NativeVector axis;
        native<void>(N::ActorAxis, actor, axis.data(), 2);
        auto dir = axis.result();
        if (!source) {
            const auto cam = native<Cam>(N::Camera);
            if (cam) dir = readVector(N::CameraDirection, cam);
        }
        if (!finite(dir)) return;
        target = {origin.x + dir.x * 40.f, origin.y + dir.y * 40.f, origin.z + dir.z * 40.f};
    }
    network.queueEvent(EventKind::ShotFired, weapon, 0, source, {target.x, target.y, target.z});
}

bool playShot(Actor actor, const Event& shot) {
    if (!valid(actor) || native<BOOL>(N::IsPlayer, actor) || native<BOOL>(N::IsDead, actor) ||
        !native<BOOL>(N::Human, actor) || falling(actor)) return false;
    const auto& t = shot.target;
    const Vector3 target{t[0], t[1], t[2]};
    const auto range = distanceSquared(position(actor), target);
    if (!std::isfinite(range) || range < 0.01f || range > 525.f * 525.f) return false;
    if (!native<BOOL>(N::HasWeapon, actor, int(shot.first)) ||
        native<float>(N::Ammo, actor, int(shot.first)) <= 0.f)
        native<void>(N::GiveWeapon, actor, int(shot.first), 1.f, FALSE, 0);
    if (native<int>(N::WeaponInHand, actor) != shot.first)
        native<void>(N::PutWeaponInHand, actor, int(shot.first), 0);
    NativeVector aim(target);
    native<void>(N::ShootAt, actor, aim.data(), 0.10f);
    return true;
}

class Replica {
public:
    Actor actor() const { return actor_; }
    bool replayShot(const Event& event, u64 now) {
        if (now < busyUntil_ || !playShot(actor_, event)) return false;
        busyUntil_ = now + 115;
        hasTarget_ = standing_ = false;
        return true;
    }
    Actor mountActor() const { return mountActor_; }
    void lost(Ride ride, u64 now) {
        if (lostRide_ == ride) return;
        lostRide_ = ride;
        if (ride != currentRide_ || !horseMatches(mountActor_, mountModel_) ||
            riddenBy(playerActor()) == mountActor_) return;
        killMount(mountActor_);
        ejection_ = {actor_, mountActor_, now};
        falls_.replay(now);
        busyUntil_ = now + 800;
        retireAt_ = now + 5000;
        attached_ = false;
    }

    bool applyHealth(u16 health) {
        if (!actor_ || !valid(actor_) || native<BOOL>(N::IsPlayer, actor_)) return false;
        if (!setActorHealthPermille(actor_, health, false)) return false;
        lastRemoteHealth_ = health;
        return true;
    }

    void reset() {
        clearActor();
        if (layout_ && native<BOOL>(N::ObjectValid, layout_)) native<void>(N::DestroyLayout, layout_);
        layout_ = 0;
        pendingModel_ = -1;
        retry_ = requestAt_ = 0;
        attachmentKnown_ = false;
        lostRide_ = thrownRide_ = {};
        ejection_ = {};
    }

    void update(u64 now, const RenderPose& pose, const RenderPose* mountPose,
                const Sample& state, Actor local, Actor relayedMount,
                Vector3 localPos, UdpSession& network, const char* tag,
                const std::filesystem::path& path) {
        Vector3 dst{pose.position[0], pose.position[1], pose.position[2]};
        if (!local || !valid(local) || !finite(localPos) || !finite(dst) ||
            (dst.x == 0.f && dst.y == 0.f && dst.z == 0.f) ||
            distanceSquared(dst, localPos) > 160.f * 160.f) {
            if (actor_ || layout_) reset();
            return;
        }
        if (actor_ && (!valid(actor_) || actor_ == local || native<BOOL>(N::IsPlayer, actor_))) {
            log(path, "Replica actor %d went stale (valid %d, local %d); respawning in 600 ms", actor_,
                valid(actor_) ? 1 : 0, local);
            removeBlip();
            actor_ = 0;
            model_ = variation_ = pendingModel_ = -1;
            respawnAt_ = now + 600;
        }
        const float heading = 2.f * std::atan2(pose.rotation[1], pose.rotation[3]) / Rad;
        const bool solo = (pose.flags & TestPartner) != 0;
        const bool attachmentChanged = attachmentKnown_ &&
                                       pose.attachmentRevision != attachmentRevision_;
        attachmentKnown_ = true;
        attachmentRevision_ = pose.attachmentRevision;
        // Without this the spawn path re-runs on the next frame and every
        // attempt leaks a handle before the previous one is destroyed.
        if (!actor_ && now < respawnAt_) return;
        if (!actor_ || model_ != state.model) {
            if (solo) dst = patrolGround(dst, localPos.y);
            if (!load(now, state.model, state.variation, dst, heading, local, path)) return;
        } else if (variation_ != state.variation) {
            // An outfit change is a variation write, not a respawn: the actor,
            // its blip, its weapon and its task state all survive it.
            native<void>(N::SetVariation, actor_, int(state.variation));
            variation_ = state.variation;
        }
        if (blip_ && blipLabel_ != tag && native<BOOL>(N::BlipValid, blip_)) {
            blipLabel_ = tag;
            native<void>(N::BlipName, blip_, blipLabel_.c_str());
        }
        if (now >= nextDiag_) {
            nextDiag_ = now + 5000;
            const auto here = position(actor_);
            log(path, "replica handle %d ped %d/%d valid %d model %d outfit %d crouch %d drawn %d distance %.1f",
                actor_, model_, variation_, valid(actor_) ? 1 : 0,
                native<int>(N::ActorEnum, actor_), native<int>(N::ActorVariation, actor_),
                crouched_ ? 1 : 0, drawn_ ? 1 : 0,
                finite(here) ? std::sqrt(distanceSquared(here, localPos)) : -1.f);
        }
        const auto actual = position(actor_);
        if (solo) {
            updateWeapon(now, NoWeapon, false);
            if (finite(actual) && now >= nextMove_) {
                nextMove_ = now + 450;
                dst = patrolGround(dst, actual.y);
                const auto horizontal = std::hypot(actual.x - dst.x, actual.z - dst.z);
                if (horizontal > 0.38f) {
                    if (standing_) native<void>(N::ClearTask, actor_);
                    NativeVector destination(dst);
                    native<void>(N::MoveTo, actor_, destination.data(), 1);
                    moving_ = true;
                    standing_ = false;
                } else {
                    if (moving_) native<void>(N::ClearTask, actor_);
                    moving_ = false;
                    if (!standing_) {
                        native<void>(N::TaskStandStill, actor_, -1.f, 0, 0);
                        standing_ = true;
                    }
                }
            }
            return;
        }
        if (const auto health = actorHealthPermille(actor_)) {
            if (*health < lastRemoteHealth_) {
                if (network.queueEvent(EventKind::Damage, static_cast<i16>(*health), 0))
                    lastRemoteHealth_ = *health;
            } else if (*health > lastRemoteHealth_) {
                lastRemoteHealth_ = *health;
            }
        }
        const bool drunk = (state.activity & Drunk) != 0;
        if (drunk != drunk_) {
            native<void>(N::SetDrunk, actor_, BOOL(drunk));
            drunk_ = drunk;
        }
        // Observe the horse before ragdoll, shooting and task early-outs.
        ejection_.advance(actor_, now);
        const Ride ride{state.mountId, pose.attachmentRevision};
        if (ride.revision && !state.mountHealth) lost(ride, now);
        if (currentRide_.id && currentRide_ != lostRide_ && horseMatches(mountActor_, mountModel_) &&
            riddenBy(local) != mountActor_) {
            const bool dead = native<BOOL>(N::IsDead, mountActor_) != FALSE;
            const auto health = dead ? u16{0} : actorHealthPermille(mountActor_).value_or(mountHealth_);
            if (health < mountHealth_ && network.queueEvent(EventKind::MountHit,
                    static_cast<i16>(health), currentRide_.token(), currentRide_.id)) {
                mountHealth_ = health;
                mountHitUntil_ = now + 1000;
                if (!health) {
                    log(path, "Reported horse death, ride %u/%u", currentRide_.id, unsigned(currentRide_.revision));
                    lost(currentRide_, now);
                }
            }
            if (ride == currentRide_ && health && state.mountHealth != mountHealth_ &&
                (state.mountHealth < mountHealth_ || now >= mountHitUntil_) &&
                setActorHealthPermille(mountActor_, state.mountHealth, false))
                mountHealth_ = state.mountHealth;
        }
        const bool down = falling(actor_);
        const bool peerDown = (state.activity & Fallen) != 0;
        if (falls_.apply(peerDown, down, now) && stagger(actor_)) busyUntil_ = now + 650;
        if (falls_.report(down, peerDown, now) && !native<BOOL>(N::IsDead, actor_)) {
            if (currentRide_.id && attached_) {
                if (network.queueEvent(EventKind::RiderThrown, 0, currentRide_.token(), currentRide_.id))
                    thrownRide_ = currentRide_;
            } else network.queueEvent(EventKind::Knockdown);
        }
        if (down || peerDown || now < busyUntil_) {
            moving_ = standing_ = hasTarget_ = false;
            return;
        }
        if (pose.attachmentRevision) {
            if (ride == lostRide_ || ride == thrownRide_ || !mountPose ||
                mountPose->attachmentRevision != ride.revision || state.pose.attachmentRevision != ride.revision ||
                mountPose->model != state.mountModel || mountPose->model < 0 ||
                !updateMount(now, *mountPose, relayedMount, attachmentChanged, local, path)) return;
            if (currentRide_ != ride) {
                currentRide_ = ride;
                mountHealth_ = state.mountHealth;
                if (!native<BOOL>(N::IsDead, mountActor_))
                    setActorHealthPermille(mountActor_, state.mountHealth, true);
            }
            if (native<BOOL>(N::IsDead, mountActor_)) return;
            moving_ = hasTarget_ = standing_ = false;
            if (!attached_) {
                native<void>(N::ActorMountActor, actor_, mountActor_);
                attached_ = true;
                nextMountAttach_ = now + 500;
            } else if (now >= nextMountAttach_ &&
                       !native<BOOL>(N::IsRiding, actor_)) {
                native<void>(N::ActorMountActor, actor_, mountActor_);
                nextMountAttach_ = now + 500;
            }
            updateWeapon(now, state.weapon, (state.pose.flags & GoldWeapon) != 0);
            return;
        }
        if (attached_ || (mountActor_ && (!ownsMount_ || now >= retireAt_))) clearMount();
        const u16 actions = state.activity & (DoorKick | HatIdle);
        if (actions && actions != lastActions_) {
            native<void>(N::SetAction, actor_, actions & DoorKick ? KickAction : HatAction);
            lastActions_ = actions;
            busyUntil_ = now + (actions & DoorKick ? 500 : 250);
            moving_ = standing_ = hasTarget_ = false;
            return;
        }
        lastActions_ = actions;
        if (actions) return;
        const bool aims = (pose.flags & Aiming) && state.weapon >= 0;
        const bool frozen = (pose.flags & Frozen) != 0;
        if (!finite(actual)) return;
        const float vx = pose.velocity[0], vz = pose.velocity[2];
        const bool crouch = (state.activity & Crouched) != 0;
        const float errorSquared = distanceSquared(actual, dst);
        const float errorDist = std::sqrt(errorSquared);
        // A task can stall against a fence or a different collision mesh.
        // Recover only after sustained divergence, never on a single late frame.
        if (errorDist < 1.8f || frozen || (state.activity & (Airborne | Jumping))) stalledSince_ = 0;
        else if (!stalledSince_ || distanceSquared(actual, stallOrigin_) > 0.36f) {
            stalledSince_ = now;
            stallOrigin_ = actual;
        }
        if (now >= nextMotionLog_) {
            nextMotionLog_ = now + 5000;
            log(path, "Playback error %.2f m vertical %.2f speed %.2f draw %d seen %.3f s",
                errorDist, dst.y - actual.y, std::hypot(vx, vz), int(native<BOOL>(N::DrawnActor, actor_)),
                native<float>(N::GameTime) - native<float>(N::OnScreen, actor_));
        }
        constexpr float ExtremeDesync = 9.f;
        const bool snapped = errorSquared > ExtremeDesync * ExtremeDesync ||
            (stalledSince_ && now - stalledSince_ >= 850);
        if (snapped) {
            stalledSince_ = 0;
            native<void>(N::ClearTask, actor_);
            moving_ = standing_ = false;
            hasTarget_ = false;
            nextMove_ = now;
            NativeVector destination(dst);
            native<void>(N::Teleport, actor_, destination.data(), FALSE, FALSE, FALSE);
            if (now >= nextSnapLog_) {
                nextSnapLog_ = now + 3000;
                log(path, "replica extreme resync %.1f m", errorDist);
            }
        }
        const auto course = stride_.plan(now, dst.x, dst.z, snapped ? 0.f : dst.x - actual.x,
            snapped ? 0.f : dst.z - actual.z, vx, vz, moving_ && hasTarget_, false, frozen,
            crouch, (state.activity & Sprinting) != 0);
        const bool moves = course.gait != 0;
        if (moving_ && !moves) {
            native<void>(N::ClearTask, actor_);
            native<void>(N::ClearMoveType, actor_);
            standing_ = false;
        }
        if (course.issue) {
            if (standing_) native<void>(N::ClearTask, actor_);
            NativeVector destination({course.x, dst.y, course.z});
            native<void>(N::MoveTo, actor_, destination.data(), course.gait);
            standing_ = false;
        }
        if (course.adjust) native<void>(N::OverrideSpeed, actor_, course.speed);
        if (!moves && !standing_) {
            native<void>(N::TaskStandStill, actor_, -1.f, 0, 0);
            standing_ = true;
        }
        moving_ = hasTarget_ = moves;

        const float headingThreshold = moves && !aims ? 12.f : 0.5f;
        if (!std::isfinite(lastHeading_) ||
            std::abs(std::remainder(heading - lastHeading_, 360.f)) > headingThreshold) {
            native<void>(N::SetHeading, actor_, heading, FALSE);
            lastHeading_ = heading;
        }

        if ((native<BOOL>(N::IsFrozen, actor_) != FALSE) != frozen)
            native<void>(N::SetFrozen, actor_, BOOL(frozen));

        updateWeapon(now, state.weapon, (state.pose.flags & GoldWeapon) != 0);
        // Task sync: the peer's posture and draw state drive the same engine
        // tasks the game would use for them, instead of being approximated by
        // a gait number alone.
        if (crouch != crouched_ && now >= nextPosture_) {
            nextPosture_ = now + 180;
            native<void>(N::TaskCrouch, actor_, BOOL(crouch));
            crouched_ = crouch;
        }
        const bool drawn = (state.activity & Drawn) != 0 && weapon_ >= 0;
        if (drawn != drawn_ && now >= nextDraw_) {
            nextDraw_ = now + 160;
            native<void>(N::TaskDrawWeapon, actor_, BOOL(drawn));
            drawn_ = drawn;
        }
        const bool aiming = (pose.flags & Aiming) && weapon_ >= 0;
        if (aiming && !(state.activity & Reloading) && now >= nextAim_) {
            nextAim_ = now + 140;
            const auto pitch = pose.aimPitch * Rad;
            const auto yaw = pose.aimYaw * Rad;
            NativeVector target({dst.x + std::cos(yaw) * std::cos(pitch) * 25.f,
                           dst.y + 1.45f + std::sin(pitch) * 25.f,
                           dst.z + std::sin(yaw) * std::cos(pitch) * 25.f});
            native<void>(N::AimAt, actor_, target.data(), 0.22f);
        }
        aiming_ = aiming;
    }

private:
    void clearMount() {
        if (attached_ && valid(actor_) && !native<BOOL>(N::IsPlayer, actor_))
            native<void>(N::ActorDismountNow, actor_);
        attached_ = false;
        if (ownsMount_ && valid(mountActor_) && !native<BOOL>(N::IsPlayer, mountActor_) &&
            riddenBy(playerActor()) != mountActor_)
            native<void>(N::DestroyActor, mountActor_);
        mountActor_ = 0;
        currentRide_ = {};
        retireAt_ = mountHitUntil_ = 0;
        mountHealth_ = 1000;
        ownsMount_ = false;
        mountModel_ = pendingMountModel_ = -1;
        mountAttachmentRevision_ = 0;
        mountMoving_ = mountStanding_ = false;
        mountRequestAt_ = mountRetry_ = nextMountAttach_ = 0;
        mountHeading_ = NAN;
    }

    bool updateMount(u64 now, const RenderPose& pose, Actor relayedMount, bool attachmentChanged,
                     Actor local, const std::filesystem::path& path) {
        if (!knownModel(pose.model)) return false;
        Vector3 dst{pose.position[0], pose.position[1], pose.position[2]};
        if (!finite(dst) || (dst.x == 0.f && dst.y == 0.f && dst.z == 0.f))
            return false;
        const float heading = 2.f * std::atan2(pose.rotation[1], pose.rotation[3]) / Rad;
        const bool validRelayed = valid(relayedMount) && relayedMount != local &&
                                  relayedMount != actor_ && horseMatches(relayedMount, pose.model) &&
                                  riddenBy(local) != relayedMount;
        if (relayedMount && !validRelayed) return false;
        if ((validRelayed && mountActor_ != relayedMount) || attachmentChanged || mountModel_ != pose.model ||
            (mountAttachmentRevision_ && mountAttachmentRevision_ != pose.attachmentRevision))
            clearMount();
        if (mountActor_ && (!valid(mountActor_) || mountActor_ == local ||
                            mountActor_ == actor_ || native<BOOL>(N::IsPlayer, mountActor_)))
            clearMount();
        if (!mountActor_) {
            if (validRelayed) {
                mountActor_ = relayedMount;
                ownsMount_ = false;
                mountModel_ = pose.model;
                mountAttachmentRevision_ = pose.attachmentRevision;
            } else {
                if (pendingMountModel_ != pose.model) {
                    pendingMountModel_ = pose.model;
                    mountRequestAt_ = now;
                    mountRetry_ = 0;
                    native<void>(N::RequestActor, int(pose.model), TRUE, FALSE);
                    log(path, "Requested remote mount model %d", pose.model);
                }
                if (now < mountRetry_) return false;
                if (!native<BOOL>(N::ActorLoaded, int(pose.model), 0)) {
                    if (now - mountRequestAt_ >= StreamTimeout) {
                        mountRequestAt_ = now;
                        mountRetry_ = now + 1000;
                        native<void>(N::RequestActor, int(pose.model), TRUE, FALSE);
                        log(path, "Remote mount model %d streaming timeout", pose.model);
                    }
                    return false;
                }
                if (!layout_ || !native<BOOL>(N::ObjectValid, layout_)) {
                    layout_ = native<Layout>(N::CreateLayout, "RDRCoopReplicaLayout");
                    if (!layout_) {
                        mountRetry_ = now + 1000;
                        log(path, "CREATE_LAYOUT failed while spawning remote mount");
                        return false;
                    }
                }
                mountActor_ = native<Actor>(N::CreateActor, layout_, "RDRCoopRemoteMount",
                    int(pose.model), Vector2{dst.x, dst.y}, dst.z, Vector2{0, heading}, 0.f);
                if (!valid(mountActor_) || mountActor_ == local || mountActor_ == actor_ ||
                    native<BOOL>(N::IsPlayer, mountActor_)) {
                    mountActor_ = 0;
                    mountRetry_ = now + 1000;
                    log(path, "Remote mount spawn rejected for model %d", pose.model);
                    return false;
                }
                ownsMount_ = true;
                mountModel_ = pose.model;
                mountAttachmentRevision_ = pose.attachmentRevision;
                native<void>(N::SetDrawActor, mountActor_, TRUE);
                native<void>(N::ClearTask, mountActor_);
                native<void>(N::DisablePerception, mountActor_);
                native<void>(N::TaskStandStill, mountActor_, -1.f, 0, 0);
                mountStanding_ = true;
                mountMoving_ = false;
                mountHeading_ = NAN;
            }
        }

        if (!horseMatches(mountActor_, pose.model) || riddenBy(local) == mountActor_) return false;
        if (native<BOOL>(N::IsDead, mountActor_)) return true;
        if (native<BOOL>(N::Horse, mountActor_)) {
            const auto rider = native<Actor>(N::GetRider, mountActor_);
            if (valid(rider) && rider != actor_) return false;
        }
        const auto actual = position(mountActor_);
        if (!finite(actual)) return false;
        const float vx = pose.velocity[0], vz = pose.velocity[2];
        const bool snapped = distanceSquared(actual, dst) > 12.f * 12.f;
        if (snapped) {
            native<void>(N::ClearTask, mountActor_);
            mountMoving_ = mountStanding_ = false;
            NativeVector destination(dst);
            native<void>(N::Teleport, mountActor_, destination.data(), FALSE, FALSE, FALSE);
        }
        const auto course = mountStride_.plan(now, dst.x, dst.z, snapped ? 0.f : dst.x - actual.x,
            snapped ? 0.f : dst.z - actual.z, vx, vz, mountMoving_, true, false);
        const bool moves = course.gait != 0;
        if (course.issue) {
            if (mountStanding_) native<void>(N::ClearTask, mountActor_);
            NativeVector destination({course.x, dst.y, course.z});
            native<void>(N::MoveTo, mountActor_, destination.data(), course.gait);
            mountStanding_ = false;
        }
        if (course.adjust) native<void>(N::OverrideSpeed, mountActor_, course.speed);
        if (!moves && !mountStanding_) {
            if (mountMoving_) native<void>(N::ClearTask, mountActor_);
            native<void>(N::TaskStandStill, mountActor_, -1.f, 0, 0);
            mountStanding_ = true;
        }
        mountMoving_ = moves;
        if (!std::isfinite(mountHeading_) ||
            std::abs(std::remainder(heading - mountHeading_, 360.f)) > (moves ? 20.f : 0.5f)) {
            native<void>(N::SetHeading, mountActor_, heading, FALSE);
            mountHeading_ = heading;
        }
        return true;
    }

    void removeBlip() {
        if (blip_ && native<BOOL>(N::BlipValid, blip_)) native<void>(N::RemoveBlip, blip_);
        blip_ = 0;
    }

    void clearActor() {
        clearMount();
        removeBlip();
        if (valid(actor_) && !native<BOOL>(N::IsPlayer, actor_))
            native<void>(N::DestroyActor, actor_);
        actor_ = 0;
        model_ = variation_ = pendingModel_ = -1;
        weapon_ = NoWeapon;
        drunk_ = aiming_ = gold_ = moving_ = crouched_ = drawn_ = false;
        standing_ = false;
        hasTarget_ = false;
        stride_ = {};
        nextAim_ = nextEquip_ = nextMove_ = nextPosture_ = nextDraw_ = 0;
        lastHeading_ = NAN;
        lastRemoteHealth_ = 1000;
        falls_ = {};
        stalledSince_ = busyUntil_ = lastActions_ = 0;
    }

    bool load(u64 now, i16 model, i16 variation, Vector3 dst, float heading, Actor local,
              const std::filesystem::path& path) {
        const char* label = characterLabel(model, variation);
        if (model != pendingModel_) {
            pendingModel_ = model;
            requestAt_ = now;
            retry_ = 0;
            native<void>(N::RequestActor, int(model), TRUE, FALSE);
            log(path, "Requested remote ped %s (%d / %d)", label, model, variation);
        }
        if (now < retry_) return false;
        if (!native<BOOL>(N::ActorLoaded, int(model), 0)) {
            if (now - requestAt_ >= StreamTimeout) {
                log(path, "Remote model streaming timeout for %s", label);
                requestAt_ = now;
                retry_ = now + 1000;
                native<void>(N::RequestActor, int(model), TRUE, FALSE);
            }
            return false;
        }

        if (!layout_ || !native<BOOL>(N::ObjectValid, layout_)) {
            layout_ = native<Layout>(N::CreateLayout, "RDRCoopReplicaLayout");
            if (!layout_) {
                retry_ = now + 1000;
                log(path, "CREATE_LAYOUT returned zero");
                return false;
            }
        }
        const char* name = actor_ && alternate_ ? "RDRCoopRemoteA" : "RDRCoopRemoteB";
        const auto spawned = native<Actor>(N::CreateActor, layout_, name, int(model),
                                           Vector2{dst.x, dst.y}, dst.z, Vector2{0, heading}, 0.f);
        if (!valid(spawned) || spawned == local || native<BOOL>(N::IsPlayer, spawned)) {
            retry_ = now + 1000;
            log(path, "Remote spawn rejected for %s. Handle %d", label, spawned);
            return false;
        }
        // Variation is best effort. Destroying the actor and retrying because
        // the outfit did not read back exactly turned into an endless
        // spawn/destroy loop for outfits this build cannot express (John
        // Marston reads back model 172). Keep the actor and report once.
        if (outfit(spawned, int(model)) != variation)
            native<void>(N::SetVariation, spawned, int(variation));
        const int actualModel = native<int>(N::ActorEnum, spawned);
        const int actualOutfit = outfit(spawned, int(model));
        if ((actualModel != model || actualOutfit != variation) && reported_ != model) {
            reported_ = model;
            log(path, "Remote %s clamped to model %d outfit %d (asked %d / %d); keeping actor",
                label, actualModel, actualOutfit, model, variation);
        }
        clearActor();
        actor_ = spawned;
        model_ = model;
        variation_ = variation;
        lastRemoteHealth_ = actorHealthPermille(actor_).value_or(1000);
        alternate_ = !alternate_;
        native<void>(N::Invulnerable, actor_, FALSE);
        native<void>(N::AllowBump, actor_, FALSE);
        native<void>(N::SetDrawActor, actor_, TRUE);
        native<void>(N::SetHeading, actor_, heading, FALSE);
        native<void>(N::ClearTask, actor_);
        native<void>(N::DisablePerception, actor_);
        native<void>(N::SetWeaponReactions, actor_, FALSE);
        native<void>(N::SetWeaponReactionFlee, actor_, FALSE);
        native<void>(N::TaskStandStill, actor_, -1.f, 0, 0);
        moving_ = false;
        standing_ = true;
        blip_ = native<Blip>(N::AddBlip, actor_, FriendBlip, 0.9f, 2, 0);
        blipLabel_.clear();
        respawnAt_ = 0;
        nextDiag_ = now + 5000;
        log(path, "Spawned %s (%d / %d) as handle %d, blip %d", label,
            model, variation, actor_, blip_);
        return true;
    }

    void updateWeapon(u64 now, i16 weapon, bool gold) {
        if (now < nextEquip_) return;
        nextEquip_ = now + 133;
        if (weapon != weapon_) {
            if (weapon_ >= 0) native<void>(N::RemoveWeapon, actor_, int(weapon_));
            weapon_ = weapon;
            gold_ = !gold;
        }
        if (weapon < 0) {
            const int held = native<int>(N::WeaponInHand, actor_);
            if (held >= 0 && held <= 37) native<void>(N::RemoveWeapon, actor_, held);
            return;
        }
        if (!native<BOOL>(N::HasWeapon, actor_, int(weapon)))
            native<void>(N::GiveWeapon, actor_, int(weapon), 1.0f, FALSE, 0);
        if (native<int>(N::WeaponInHand, actor_) != weapon)
            native<void>(N::PutWeaponInHand, actor_, int(weapon), 0);
        if (gold != gold_) {
            native<void>(N::SetGold, actor_, int(weapon), BOOL(gold));
            gold_ = gold;
        }
    }

    Actor actor_{};
    Actor mountActor_{};
    Blip blip_{};
    std::string blipLabel_;
    Layout layout_{};
    i16 model_{-1}, variation_{-1}, pendingModel_{-1};
    i16 mountModel_{-1}, pendingMountModel_{-1};
    i16 reported_{-1};  // last ped whose clamped variation was logged
    i16 weapon_{NoWeapon};
    bool drunk_{}, alternate_{}, aiming_{}, gold_{}, moving_{}, standing_{}, crouched_{}, drawn_{};
    Stride stride_, mountStride_;
    Vector3 stallOrigin_{};
    bool hasTarget_{};
    u64 stalledSince_{};
    float lastHeading_{NAN};
    float mountHeading_{NAN};
    u64 requestAt_{}, retry_{}, nextAim_{}, nextEquip_{}, nextMove_{}, nextPosture_{}, nextDraw_{};
    u64 mountRequestAt_{}, mountRetry_{}, nextMountAttach_{};
    u64 respawnAt_{}, nextDiag_{}, nextSnapLog_{}, nextMotionLog_{};
    u16 attachmentRevision_{};
    u16 mountAttachmentRevision_{};
    Ride currentRide_, lostRide_, thrownRide_;
    Ejection ejection_;
    u16 mountHealth_{1000};
    u64 mountHitUntil_{}, retireAt_{};
    bool attachmentKnown_{}, attached_{}, ownsMount_{}, mountMoving_{}, mountStanding_{};
    u16 lastRemoteHealth_{1000}, lastActions_{};
    FallMirror falls_;
    u64 busyUntil_{};
};

class DoorSynchronizer {
public:
    void reset() {
        observations_.clear();
        suppressions_.clear();
        nextScan_ = 0;
    }

    void apply(u64 now, UdpSession& network) {
        for (const auto& delta : network.takeDoors()) {
            NativeVector probe({delta.probe[0], delta.probe[1], delta.probe[2]});
            const int door = native<int>(N::FindNearestDoor, probe.data(), 4.5f);
            if (!door || !native<BOOL>(N::DoorValid, door)) continue;
            const bool locked = native<BOOL>(N::DoorLocked, door) != FALSE;
            const bool open = native<BOOL>(N::DoorOpened, door) != FALSE ||
                              native<BOOL>(N::DoorOpening, door) != FALSE;
            if (locked != delta.locked) native<void>(N::SetDoorLock, door, int(delta.locked));
            if (open != delta.open) {
                if (delta.open) {
                    native<void>(N::OpenDoorDirection, door, 1);
                    native<int>(N::SetDoorCurrentSpeed, door, 2.f, 2.f);
                } else {
                    native<void>(N::CloseDoor, door, 2.f);
                }
                suppressions_.push_back({door, delta.locked, delta.open, now + 2500});
            }
            if (locked != delta.locked && open == delta.open)
                suppressions_.push_back({door, delta.locked, delta.open, now + 2500});
            updateObservation(door, delta, now);
        }
    }

    void scan(Actor local, u64 now, UdpSession& network) {
        if (!local || !valid(local) || !network.connected() || now < nextScan_) return;
        nextScan_ = now + 250;
        const auto center = position(local);
        if (!finite(center)) return;
        std::vector<int> seen;
        seen.reserve(25);
        for (int x = -2; x <= 2; ++x) {
            for (int z = -2; z <= 2; ++z) {
                const Vector3 point{center.x + float(x) * 3.5f, center.y,
                                    center.z + float(z) * 3.5f};
                NativeVector probe(point);
                const int door = native<int>(N::FindNearestDoor, probe.data(), 3.2f);
                if (!door || !native<BOOL>(N::DoorValid, door) ||
                    std::find(seen.begin(), seen.end(), door) != seen.end()) continue;
                seen.push_back(door);
                const bool locked = native<BOOL>(N::DoorLocked, door) != FALSE;
                const bool open = native<BOOL>(N::DoorOpened, door) != FALSE ||
                                  native<BOOL>(N::DoorOpening, door) != FALSE;
                auto found = std::find_if(observations_.begin(), observations_.end(),
                    [door](const Observation& observation) { return observation.handle == door; });
                if (found == observations_.end()) {
                    DoorDelta initial{0, {point.x, point.y, point.z}, locked, open};
                    observations_.push_back({door, initial, now, now + 3000});
                    if (network.worldAuthority() && network.remote()) network.queueDoor(initial);
                    continue;
                }
                found->lastSeen = now;
                if (suppressLocalEcho(door, locked, open, now)) {
                    found->state.locked = locked;
                    found->state.open = open;
                    continue;
                }
                if (found->state.locked != locked || found->state.open != open ||
                    (network.worldAuthority() && network.remote() && now >= found->refresh)) {
                    found->refresh = now + 3000;
                    DoorDelta delta{0, {point.x, point.y, point.z}, locked, open};
                    if (network.queueDoor(delta)) found->state = delta;
                }
            }
        }
        std::erase_if(observations_, [now](const Observation& observation) {
            return now - observation.lastSeen > 5000;
        });
        std::erase_if(suppressions_, [now](const Suppression& suppression) {
            return now >= suppression.expiresAt;
        });
    }

private:
    struct Observation { int handle; DoorDelta state; u64 lastSeen, refresh{}; };
    struct Suppression { int handle; bool locked, open; u64 expiresAt; };

    bool suppressLocalEcho(int door, bool locked, bool open, u64 now) {
        for (auto it = suppressions_.begin(); it != suppressions_.end();) {
            if (now >= it->expiresAt) {
                it = suppressions_.erase(it);
                continue;
            }
            if (it->handle == door) {
                const bool matches = it->locked == locked && it->open == open;
                if (matches) it = suppressions_.erase(it);
                return true;
            }
            ++it;
        }
        return false;
    }

    void updateObservation(int door, const DoorDelta& state, u64 now) {
        auto found = std::find_if(observations_.begin(), observations_.end(),
            [door](const Observation& observation) { return observation.handle == door; });
        if (found == observations_.end())
            observations_.push_back({door, state, now});
        else {
            found->state = state;
            found->lastSeen = now;
        }
    }

    std::vector<Observation> observations_;
    std::vector<Suppression> suppressions_;
    u64 nextScan_{};
};

std::optional<Pose> capturePose(Actor actor, Entity id) {
    if (!actor || !valid(actor)) return {};
    Pose pose{};
    const auto p = position(actor);
    if (!finite(p) || !quantizePosition({p.x, p.y, p.z}, pose.cell, pose.positionCm)) return {};
    const auto heading = native<float>(N::Heading, actor);
    if (!std::isfinite(heading)) return {};
    const auto half = std::remainder(heading, 360.f) * Rad * 0.5f;
    const auto rotation = packRotation({0.f, std::sin(half), 0.f, std::cos(half)});
    if (!rotation) return {};
    pose.id = id;
    pose.rotation = *rotation;
    const auto velocity = readVector(N::Velocity, actor);
    if (finite(velocity)) {
        const auto cmPerSecond = [](float v) { return static_cast<i16>(
            std::lround(std::clamp(v * 100.f, -32767.f, 32767.f))); };
        pose.velocityCms = {cmPerSecond(velocity.x), cmPerSecond(velocity.y),
                            cmPerSecond(velocity.z)};
    }
    return pose;
}

class NpcSynchronizer {
public:
    bool replayShot(const Event& event, u64 now) {
        auto it = replicas_.find(event.source);
        if (it == replicas_.end()) return false;
        auto& npc = it->second;
        if (npc.dead || !(npc.flags & NpcHuman)) return true;
        if (now < npc.busyUntil || !playShot(npc.actor, event)) return false;
        npc.busyUntil = now + 115;
        npc.moving = npc.standing = false;
        return true;
    }

    Entity hostId(Actor horse) const {
        if (!horse) return 0;
        for (const auto& [id, npc] : replicas_)
            if (npc.actor == horse) return id;
        return 0;
    }

    Actor borrowedHorse(Entity id, i16 model, u64 now) const {
        const auto it = published_.find(id);
        if (it == published_.end() || it->second.human || it->second.model != model ||
            now - it->second.at > 1500) return 0;
        const auto actor = it->second.actor;
        return horseMatches(actor, model) ? actor : 0;
    }

    Actor actorFor(Entity id) const {
        if (!id) return 0;
        const auto found = replicas_.find(id);
        return found != replicas_.end() && valid(found->second.actor) ? found->second.actor : 0;
    }

    void reset() {
        for (auto& [id, npc] : replicas_) {
            (void)id;
            clearActor(npc);
        }
        replicas_.clear();
        published_.clear();
        roster_.reset();
        if (layout_ && native<BOOL>(N::ObjectValid, layout_))
            native<void>(N::DestroyLayout, layout_);
        layout_ = 0;
        nextScan_ = 0;
        lastNpcAt_ = 0;
        if (ambientSuppressed_) {
            native<void>(N::EnableAmbientSpawning, TRUE);
            ambientSuppressed_ = false;
        }
    }

    void update(bool enabled, Actor local, Actor remotePlayer, Actor remoteMount,
                u64 now, UdpSession& network, const std::filesystem::path& path) {
        if (!enabled) {
            if (!replicas_.empty()) reset();
            if (ambientSuppressed_) {
                native<void>(N::EnableAmbientSpawning, TRUE);
                ambientSuppressed_ = false;
            }
            network.takeNpcHits();
            network.takeRoster();
            network.takeNpcs();
            return;
        }
        if (const auto update = network.takeRoster()) {
            roster_ = update;
            lastNpcAt_ = now;
            for (auto& [id, npc] : replicas_) {
                npc.membership.scan(update->tick, update->contains(id));
            }
        }
        for (const auto& received : network.takeNpcs()) {
            const auto& sample = received.sample;
            if (roster_ && !newer(sample.tick, roster_->tick) && !roster_->contains(sample.id))
                continue;
            auto& npc = replicas_[sample.id];
            if (npc.model != sample.model) {
                clearActor(npc);
                npc.history.clear();
                npc.killed = false;
                npc.model = sample.model;
                npc.variation = sample.variation;
            }
            if (!npc.history.push(sample.tick, sample.pose, sample.model)) continue;
            if (npc.variation != sample.variation) {
                npc.variation = sample.variation;
                if (valid(npc.actor)) native<void>(N::SetVariation, npc.actor, int(npc.variation));
            }
            npc.membership.observe(sample.tick);
            if (npc.mountId != sample.mountId) npc.nextAttach = 0;
            npc.mountId = sample.mountId;
            npc.flags = sample.flags;
            npc.weapon = sample.weapon;
            lastNpcAt_ = npc.lastReceived = received.receivedAt;
            npc.health = sample.healthPermille;
            npc.dead = (sample.flags & NpcDead) != 0;
        }

        if (!network.connected() || network.worldAuthority()) {
            if (ambientSuppressed_) {
                native<void>(N::EnableAmbientSpawning, TRUE);
                ambientSuppressed_ = false;
            }
            if (network.worldAuthority()) {
                for (const auto& hit : network.takeNpcHits()) {
                    const auto entry = published_.find(hit.npcId);
                    if (entry == published_.end() || now - entry->second.at > 1500) continue;
                    const Actor target = static_cast<Actor>(hit.npcId);
                    if (reservedActor(target, local, remotePlayer, remoteMount) || !valid(target) ||
                        native<BOOL>(N::IsPlayer, target))
                        continue;
                    if (native<int>(N::ActorEnum, target) != entry->second.model) continue;
                    if ((hit.flags & NpcFallen) && now >= entry->second.nextFall) {
                        entry->second.nextFall = now + 1600;
                        stagger(target);
                    }
                    setActorHealthPermille(target, hit.healthPermille, true);
                    if ((hit.flags & NpcDead) != 0 && !native<BOOL>(N::IsDead, target))
                        native<void>(N::KillActor, target);
                }
                if (!network.remote() || now - network.receivedAt() > 900) return;
                publish(local, remotePlayer, remoteMount, now, network);
                for (auto& [id, source] : published_) {
                    if (!source.human || now - source.at > 300) continue;
                    const auto actor = static_cast<Actor>(id);
                    if (!reservedActor(actor, local, remotePlayer, remoteMount) && valid(actor) &&
                        !native<BOOL>(N::IsPlayer, actor))
                        observeShot(actor, id, source.shots, now, network);
                }
            } else {
                network.takeNpcHits();
            }
            return;
        }
        network.takeNpcHits();

        // Let the engine retire eligible ambient actors once on takeover.
        // Never iterate over arbitrary guest actors and destroy them manually.
        const bool suppress = local && !native<BOOL>(N::CutscenePlaying) && lastNpcAt_ && now - lastNpcAt_ < 1800;
        if (ambientSuppressed_ != suppress) {
            native<void>(N::EnableAmbientSpawning, BOOL(!suppress));
            if (suppress && !native<BOOL>(N::IsRiding, local))
                native<void>(N::ClearAmbient);
            ambientSuppressed_ = suppress;
        }

        const Actor localHorse = riddenBy(local);
        for (auto it = replicas_.begin(); it != replicas_.end();) {
            auto& npc = it->second;
            if (localHorse && npc.actor == localHorse) {
                ++it; // Rider owns locomotion and damage until dismount.
                continue;
            }
            if (npc.membership.expired() || !npc.lastReceived || now < npc.lastReceived ||
                now - npc.lastReceived > 1800) {
                clearActor(npc);
                it = replicas_.erase(it);
                continue;
            }
            if (npc.actor && npc.actor == remoteMount && network.remote() &&
                network.remote()->mountId == it->first) {
                ++it; // The rider stream owns movement while mounted.
                continue;
            }
            // All actors use the host timeline. Keep two extra player ticks for
            // the sparser NPC stream, independent of packet arrival spacing.
            const auto pose = npc.history.sample(network.playoutTick(now) - 2u,
                network.playoutFraction(now), static_cast<float>(SenderTickIntervalMs) / 1000.f);
            if (pose && ensureActor(it->first, npc, *pose, local, now, path))
                moveActor(it->first, npc, *pose, now, network);
            ++it;
        }
    }

private:
    struct ReplicaNpc {
        MotionHistory history;
        Actor actor{};
        i16 model{-1}, variation{-1}, pendingModel{-1};
        u16 health{1000}, appliedHealth{0xffff};
        Entity mountId{};
        Stride stride;
        u64 lastReceived{}, requestAt{}, retryAt{}, nextAttach{}, nextAiControl{};
        float heading{NAN};
        bool horse{}, dead{}, killed{}, moving{}, standing{true};
        u8 flags{}, appliedFlags{};
        Membership membership;
        i16 weapon{NoWeapon}, equipped{NoWeapon};
        FallMirror falls;
        u64 busyUntil{}, hitUntil{};
    };

    struct Source {
        Actor actor{};
        u64 at{}, nextFall{};
        i16 model{-1};
        bool human{};
        ShotDetector shots;
    };

    void publish(Actor local, Actor remotePlayer, Actor remoteMount, u64 now, UdpSession& network) {
        if (!local || !valid(local) || now < nextScan_) return;
        nextScan_ = now + NpcSendIntervalMs;
        const auto center = position(local);
        if (!finite(center)) return;
        std::array<int, 256> handles{};
        const auto found = worldGetAllActors(handles.data(), static_cast<int>(handles.size()));
        const auto count = std::clamp(found, 0, static_cast<int>(handles.size()));
        std::vector<std::pair<float, NpcSnapshot>> nearby;
        nearby.reserve(MaxNearbyNpcs);
        const auto guest = valid(remotePlayer) ? position(remotePlayer) : center;
        // Keep the host roster entry alive while its movement is delegated.
        if (remoteMount && network.remote() && network.remote()->hostMount) {
            const auto entry = published_.find(network.remote()->hostMount);
            if (entry != published_.end() && entry->second.actor == remoteMount &&
                horseMatches(remoteMount, entry->second.model)) entry->second.at = now;
        }
        std::erase_if(published_, [now](const auto& pair) { return now - pair.second.at > 1800; });
        for (int i = 0; i < count; ++i) {
            const Actor actor = handles[static_cast<std::size_t>(i)];
            if (reservedActor(actor, local, remotePlayer, remoteMount) ||
                !valid(actor) || native<BOOL>(N::IsPlayer, actor))
                continue;
            const auto point = position(actor);
            if (!finite(point)) continue;
            const float distance = std::min(distanceSquared(point, center), distanceSquared(point, guest));
            if (distance > InterestMeters * InterestMeters) continue;
            NpcSnapshot sample{};
            sample.id = static_cast<Entity>(actor);
            sample.model = static_cast<i16>(native<int>(N::ActorEnum, actor));
            if (!knownModel(sample.model)) continue;
            sample.variation = static_cast<i16>(
                std::clamp(outfit(actor, sample.model), 0, 63));
            const auto health = actorHealthPermille(actor);
            const auto pose = capturePose(actor, sample.id);
            if (!health || !pose) continue;
            sample.healthPermille = *health;
            sample.pose = *pose;
            if (native<BOOL>(N::IsDead, actor)) sample.flags |= NpcDead;
            if (native<BOOL>(N::Human, actor)) {
                sample.flags |= NpcHuman;
                if (native<BOOL>(N::IsDrunk, actor)) sample.flags |= NpcDrunk;
                if (!(sample.flags & NpcDead)) {
                    const auto horse = riddenBy(actor);
                    if (valid(horse) && native<BOOL>(N::Horse, horse))
                        sample.mountId = static_cast<Entity>(horse);
                }
                if (native<BOOL>(N::IsCrouching, actor)) sample.flags |= NpcCrouched;
                if (native<BOOL>(N::IsWeaponDrawn, actor)) sample.flags |= NpcDrawn;
                if (native<BOOL>(N::ReloadingNow, actor)) sample.flags |= NpcReloading;
                if (falling(actor)) sample.flags |= NpcFallen;
                const auto weapon = static_cast<i16>(native<int>(N::WeaponInHand, actor));
                if (knownWeapon(weapon)) sample.weapon = weapon;
            }
            // Prefer ongoing interactions and keep the cutoff stable in crowds.
            const float bias = published_.contains(sample.id) ? 0.8f : 1.f;
            const bool active = sample.flags & (NpcDrawn | NpcFallen);
            nearby.emplace_back(distance * bias * (active ? 0.5f : 1.f), sample);
        }
        std::sort(nearby.begin(), nearby.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
        std::array<NpcSnapshot, MaxNearbyNpcs> samples{};
        const auto countToSend = selectNpcs(nearby, samples);
        for (std::size_t i = 0; i < countToSend; ++i) {
            auto& source = published_[samples[i].id];
            if (source.model != samples[i].model) source = {};
            source.actor = static_cast<Actor>(samples[i].id);
            source.model = samples[i].model;
            source.at = now;
            source.human = (samples[i].flags & NpcHuman) != 0;
        }
        network.submitNpcs({samples.data(), countToSend});
    }

    bool ensureActor(Entity id, ReplicaNpc& npc, const RenderPose& pose, Actor local,
                     u64 now, const std::filesystem::path& path) {
        if (npc.actor && (!valid(npc.actor) || npc.actor == local ||
                          native<BOOL>(N::IsPlayer, npc.actor))) {
            clearActor(npc);
        }
        if (npc.actor) return true;
        const auto model = static_cast<i16>(pose.model);
        if (!knownModel(model)) return false;
        if (npc.pendingModel != model) {
            npc.pendingModel = model;
            npc.requestAt = now;
            npc.retryAt = 0;
            native<void>(N::RequestActor, int(model), TRUE, FALSE);
        }
        if (now < npc.retryAt) return false;
        if (!native<BOOL>(N::ActorLoaded, int(model), 0)) {
            if (now - npc.requestAt >= StreamTimeout) {
                npc.requestAt = now;
                npc.retryAt = now + 1000;
                native<void>(N::RequestActor, int(model), TRUE, FALSE);
            }
            return false;
        }
        if (!layout_ || !native<BOOL>(N::ObjectValid, layout_)) {
            layout_ = native<Layout>(N::CreateLayout, "RDRCoopNpcLayout");
            if (!layout_) {
                npc.retryAt = now + 1000;
                log(path, "CREATE_LAYOUT failed while spawning replicated NPC");
                return false;
            }
        }
        const Vector3 dst{pose.position[0], pose.position[1], pose.position[2]};
        const float heading = 2.f * std::atan2(pose.rotation[1], pose.rotation[3]) / Rad;
        const auto name = "RDRCoopNpc" + std::to_string(id);
        const auto actor = native<Actor>(N::CreateActor, layout_, name.c_str(), int(model),
            Vector2{dst.x, dst.y}, dst.z, Vector2{0.f, heading}, 0.f);
        if (!valid(actor) || actor == local || native<BOOL>(N::IsPlayer, actor)) {
            npc.retryAt = now + 1000;
            return false;
        }
        npc.actor = actor;
        npc.horse = native<BOOL>(N::Horse, actor) != FALSE;
        native<void>(N::SetVariation, actor, int(npc.variation));
        native<void>(N::Invulnerable, actor, FALSE);
        native<void>(N::SetDrawActor, actor, TRUE);
        suppressAi(actor, true);
        native<void>(N::TaskStandStill, actor, -1.f, 0, 0);
        npc.standing = true;
        npc.moving = false;
        npc.heading = NAN;
        npc.appliedHealth = 0xffff;
        npc.killed = false;
        npc.nextAttach = 0;
        return true;
    }

    void moveActor(Entity id, ReplicaNpc& npc, const RenderPose& pose, u64 now, UdpSession& network) {
        if (!npc.actor || !valid(npc.actor)) return;
        if (npc.killed && !npc.dead) {
            if (now < npc.hitUntil) return;
            clearActor(npc);
            npc.killed = false;
            npc.requestAt = 0;
            return;
        }
        if (npc.dead) {
            if (!npc.killed) {
                setActorHealthPermille(npc.actor, 0, false);
                native<void>(N::KillActor, npc.actor);
                npc.killed = true;
            }
            return;
        }
        const bool localDead = native<BOOL>(N::IsDead, npc.actor) != FALSE;
        const auto localHealth = actorHealthPermille(npc.actor);
        if (localDead) {
            if (!npc.killed) {
                network.queueNpcHit(id, 0, true);
                npc.hitUntil = now + 900;
                npc.killed = true;
                npc.appliedHealth = 0;
            }
            return;
        }
        if (localHealth && npc.appliedHealth != 0xffff && *localHealth < npc.appliedHealth) {
            network.queueNpcHit(id, *localHealth, false);
            npc.hitUntil = now + 900;
            npc.appliedHealth = *localHealth;
        } else if (npc.health != npc.appliedHealth &&
                   (npc.health < npc.appliedHealth || now >= npc.hitUntil)) {
            setActorHealthPermille(npc.actor, npc.health, false);
            npc.appliedHealth = npc.health;
        }

        if (npc.flags & NpcHuman) {
            const bool down = falling(npc.actor);
            const bool hostDown = (npc.flags & NpcFallen) != 0;
            if (npc.falls.apply(hostDown, down, now) && stagger(npc.actor))
                npc.busyUntil = now + 650;
            if (npc.falls.report(down, hostDown, now) && localHealth)
                network.queueNpcHit(id, *localHealth, false, true);
            if (down || hostDown || now < npc.busyUntil) {
                npc.moving = npc.standing = false;
                return;
            }
            const auto changed = npc.flags ^ npc.appliedFlags;
            if (npc.weapon != npc.equipped) {
                if (npc.equipped >= 0) native<void>(N::RemoveWeapon, npc.actor, int(npc.equipped));
                npc.equipped = npc.weapon;
                if (npc.weapon >= 0) {
                    if (!native<BOOL>(N::HasWeapon, npc.actor, int(npc.weapon)))
                        native<void>(N::GiveWeapon, npc.actor, int(npc.weapon), 1.f, FALSE, 0);
                    native<void>(N::PutWeaponInHand, npc.actor, int(npc.weapon), 0);
                }
            }
            if (changed & NpcDrunk)
                native<void>(N::SetDrunk, npc.actor, BOOL((npc.flags & NpcDrunk) != 0));
            if (changed & NpcCrouched)
                native<void>(N::TaskCrouch, npc.actor, BOOL((npc.flags & NpcCrouched) != 0));
            if (changed & NpcDrawn)
                native<void>(N::TaskDrawWeapon, npc.actor, BOOL((npc.flags & NpcDrawn) != 0));
            npc.appliedFlags = npc.flags;
            // A mounted rider must never run a second navigation task.
            const auto current = riddenBy(npc.actor);
            if (npc.mountId || current) {
                npc.moving = npc.standing = false;
                const auto horse = replicas_.find(npc.mountId);
                if (npc.mountId && horse == replicas_.end()) return;
                const Actor target = npc.mountId ? horse->second.actor : 0;
                if (current && current != target) {
                    if (now >= npc.nextAttach) {
                        native<void>(N::ActorDismountNow, npc.actor);
                        npc.nextAttach = now + 250;
                    }
                    return;
                }
                if (!target || current || now < npc.nextAttach || horse->second.dead ||
                    !horse->second.horse || (horse->second.flags & NpcHuman) || !valid(target) ||
                    native<BOOL>(N::IsDead, target) || native<BOOL>(N::IsPlayer, target) ||
                    valid(native<Actor>(N::GetRider, target))) return;
                const auto saddle = position(target);
                const auto gap = distanceSquared(saddle, position(npc.actor));
                const Vector3 hostPosition{pose.position[0], pose.position[1], pose.position[2]};
                if (!std::isfinite(gap) || !finite(hostPosition) ||
                    distanceSquared(saddle, hostPosition) > 8.f * 8.f) return;
                native<void>(N::ClearTask, npc.actor);
                // The horse can travel well ahead while the rider model streams.
                if (gap > 8.f * 8.f) {
                    NativeVector destination(hostPosition);
                    native<void>(N::Teleport, npc.actor, destination.data(), FALSE, FALSE, FALSE);
                }
                native<void>(N::ActorMountActor, npc.actor, target);
                npc.nextAttach = now + 600;
                return;
            }
            if (npc.flags & NpcReloading) return;
        }

        if (now >= npc.nextAiControl) {
            suppressAi(npc.actor);
            npc.nextAiControl = now + 1000;
        }
        const Vector3 target{pose.position[0], pose.position[1], pose.position[2]};
        const auto actual = position(npc.actor);
        if (!finite(target) || !finite(actual)) return;
        const float errorSquared = distanceSquared(actual, target);
        const bool snapped = errorSquared > 12.f * 12.f;
        if (snapped) {
            native<void>(N::ClearTask, npc.actor);
            NativeVector destination(target);
            native<void>(N::Teleport, npc.actor, destination.data(), FALSE, FALSE, FALSE);
            npc.standing = false;
            npc.moving = false;
        }
        const auto course = npc.stride.plan(now, target.x, target.z,
            snapped ? 0.f : target.x - actual.x, snapped ? 0.f : target.z - actual.z,
            pose.velocity[0], pose.velocity[2], npc.moving, npc.horse, false, (npc.flags & NpcCrouched) != 0);
        const bool moving = course.gait != 0;
        if (course.issue) {
            if (npc.standing) native<void>(N::ClearTask, npc.actor);
            NativeVector destination({course.x, target.y, course.z});
            native<void>(N::MoveTo, npc.actor, destination.data(), course.gait);
            npc.standing = false;
        }
        if (course.adjust) native<void>(N::OverrideSpeed, npc.actor, course.speed);
        if (!moving && !npc.standing) {
            if (npc.moving) native<void>(N::ClearTask, npc.actor);
            native<void>(N::TaskStandStill, npc.actor, -1.f, 0, 0);
            npc.standing = true;
        }
        npc.moving = moving;
        const float heading = 2.f * std::atan2(pose.rotation[1], pose.rotation[3]) / Rad;
        if (!std::isfinite(npc.heading) ||
            std::abs(std::remainder(heading - npc.heading, 360.f)) > (moving ? 20.f : 1.f)) {
            native<void>(N::SetHeading, npc.actor, heading, FALSE);
            npc.heading = heading;
        }
    }

    void suppressAi(Actor actor, bool clearTask = false) {
        if (clearTask) native<void>(N::ClearTask, actor);
        native<void>(N::DisablePerception, actor);
        native<void>(N::SetWeaponReactions, actor, FALSE);
        native<void>(N::SetWeaponReactionFlee, actor, FALSE);
    }

    void clearActor(ReplicaNpc& npc) {
        if (valid(npc.actor) && !native<BOOL>(N::IsPlayer, npc.actor) && riddenBy(playerActor()) != npc.actor)
            native<void>(N::DestroyActor, npc.actor);
        npc.actor = 0;
        npc.equipped = NoWeapon;
        npc.appliedFlags = 0;
        npc.falls = {};
        npc.busyUntil = npc.hitUntil = 0;
        npc.moving = false;
        npc.standing = true;
        npc.heading = NAN;
        npc.appliedHealth = 0xffff;
        npc.killed = false;
    }

    std::optional<NpcRoster> roster_;
    std::unordered_map<Entity, Source> published_;
    std::unordered_map<Entity, ReplicaNpc> replicas_;
    Layout layout_{};
    u64 nextScan_{};
    u64 lastNpcAt_{};
    bool ambientSuppressed_{};
};

class PropSynchronizer {
public:
    void reset() {
        for (auto& [id, prop] : replicas_) {
            (void)id;
            if (!movableProp(prop.object)) continue;
            setPosition(prop.object, prop.localPosition);
            setOrientation(prop.object, prop.localOrientation);
        }
        replicas_.clear();
        sources_.clear();
        if (layout_ && native<BOOL>(N::ObjectValid, layout_))
            native<void>(N::DestroyLayout, layout_);
        layout_ = 0;
        nextScan_ = 0;
    }

    void update(bool enabled, Actor local, u64 now, UdpSession& network) {
        const auto generation = network.generation();
        if (generation_ && generation != generation_) reset();
        generation_ = generation;
        if (!enabled) {
            if (!replicas_.empty()) reset();
            network.takeProps();
            return;
        }
        if (network.worldAuthority()) {
            publish(local, now, network);
            return;
        }
        const bool hasCenter = local && valid(local);
        const auto center = hasCenter ? position(local) : Vector3{};
        for (const auto& received : network.takeProps()) {
            const auto& sample = received.sample;
            if (hasCenter && finite(center) &&
                distanceSquared(center, nativeVector(sample.position)) > 120.f * 120.f)
                continue;
            auto found = replicas_.find(sample.id);
            if (found != replicas_.end() && !movableProp(found->second.object)) {
                replicas_.erase(found);
                found = replicas_.end();
            }
            if (found == replicas_.end()) {
                const int object = findObject(sample.origin, sample.model);
                if (!object) continue;
                PropReplica replica{};
                replica.object = object;
                replica.localPosition = vector(readVector(N::GetObjectPosition, object));
                replica.localOrientation = vector(readVector(N::GetObjectOrientation, object));
                replica.startPosition = replica.localPosition;
                replica.startOrientation = replica.localOrientation;
                found = replicas_.emplace(sample.id, replica).first;
            }
            auto& replica = found->second;
            const auto current = vector(readVector(N::GetObjectPosition, replica.object));
            const auto currentOrientation =
                vector(readVector(N::GetObjectOrientation, replica.object));
            replica.startPosition = current;
            replica.startOrientation = currentOrientation;
            replica.targetPosition = (sample.flags & 1u) ? sample.position : sample.origin;
            replica.targetOrientation = sample.orientation;
            replica.targetVelocity = (sample.flags & 1u) ? sample.velocity : Vec{};
            replica.startedAt = received.receivedAt;
            replica.blending = true;
            replica.hold = (sample.flags & 1u) != 0;
        }

        for (auto it = replicas_.begin(); it != replicas_.end();) {
            auto& replica = it->second;
            if (!movableProp(replica.object)) {
                it = replicas_.erase(it);
                continue;
            }
            // Release physics when the host stops reporting this prop.
            if (now - replica.startedAt > 4 * PropSendIntervalMs) {
                it = replicas_.erase(it);
                continue;
            }
            if (!replica.hold && !replica.blending) {
                ++it;
                continue;
            }
            const double elapsed = now > replica.startedAt ? double(now - replica.startedAt) : 0.0;
            const float amount = static_cast<float>(std::clamp(
                elapsed / PropSendIntervalMs, 0.0, 1.0));
            Vec position{}, orientation{};
            for (std::size_t axis = 0; axis < 3; ++axis) {
                position[axis] = std::lerp(replica.startPosition[axis],
                                            replica.targetPosition[axis], amount);
                const float delta = std::remainder(replica.targetOrientation[axis] -
                                                    replica.startOrientation[axis], 360.f);
                orientation[axis] = replica.startOrientation[axis] + delta * amount;
            }
            setPosition(replica.object, position);
            setOrientation(replica.object, orientation);
            setVelocity(replica.object, replica.hold ? replica.targetVelocity : Vec{});
            if (amount >= 1.f && !replica.hold) replica.blending = false;
            ++it;
        }
    }

private:
    struct Query {
        int volume{}, objectSet{};
        ~Query() {
            if (volume && native<BOOL>(N::IsVolumeValid, volume))
                native<void>(N::DestroyVolume, volume);
            if (objectSet && native<BOOL>(N::IsObjectSetValid, objectSet))
                native<void>(N::DestroyObjectSet, objectSet);
        }
        Query() = default;
        Query(const Query&) = delete;
        Query& operator=(const Query&) = delete;
    };
    struct SourceProp {
        std::array<char, PropModelNameBytes> model{};
        Vec origin{}, originalOrientation{};
        u64 lastSeen{}, restoreUntil{};
        bool moved{};
    };
    struct PropReplica {
        int object{};
        Vec localPosition{}, localOrientation{};
        Vec startPosition{}, startOrientation{};
        Vec targetPosition{}, targetOrientation{}, targetVelocity{};
        u64 startedAt{};
        bool blending{}, hold{};
    };

    static Vec vector(Vector3 value) { return {value.x, value.y, value.z}; }
    static Vector3 nativeVector(const Vec& value) { return {value[0], value[1], value[2]}; }

    static void setPosition(int object, const Vec& position) {
        if (object && native<BOOL>(N::ObjectValid, object))
            native<int>(N::SetObjectPosition, object, Vector2{position[0], position[1]},
                        position[2]);
    }

    static void setOrientation(int object, const Vec& orientation) {
        if (object && native<BOOL>(N::ObjectValid, object))
            native<int>(N::SetObjectOrientation, object, Vector2{orientation[0], orientation[1]},
                        orientation[2]);
    }

    static void setVelocity(int object, const Vec& velocity) {
        if (object && native<BOOL>(N::ObjectValid, object)) {
            NativeVector v({velocity[0], velocity[1], velocity[2]});
            native<int>(N::SetPropVelocity, object, v.data());
        }
    }

    bool ensureLayout() {
        if (layout_ && native<BOOL>(N::ObjectValid, layout_)) return true;
        layout_ = native<Layout>(N::CreateLayout, "RDRCoopPropSyncLayout");
        return layout_ != 0;
    }

    bool openQuery(Query& query, const Vec& center, const Vec& extents) {
        if (!ensureLayout()) return false;
        // The PC script VM packs each value vector into two 64-bit slots.
        query.volume = native<int>(N::CreateVolumeInLayout, layout_, "RDRCoopPropVolume", 2,
            Vector2{center[0], center[1]}, center[2], Vector2{}, 0.f,
            Vector2{extents[0], extents[1]}, extents[2]);
        if (!query.volume || !native<BOOL>(N::IsVolumeValid, query.volume)) return false;
        query.objectSet = native<int>(N::CreateObjectSet, "RDRCoopPropSet", layout_, -1, TRUE);
        if (!query.objectSet || !native<BOOL>(N::IsObjectSetValid, query.objectSet)) return false;
        native<int>(N::LocatePhysInsts, query.objectSet, query.volume, "", 1);
        return true;
    }

    static bool movableProp(int object) {
        return object && native<BOOL>(N::ObjectValid, object) &&
               native<int>(N::AsProp, object) == object && !native<BOOL>(N::PropFixed, object);
    }

    static bool modelName(int object, std::array<char, PropModelNameBytes>& output) {
        const char* name = native<const char*>(N::GetObjectModelName, object);
        if (!name || !name[0]) return false;
        std::size_t length{};
        while (length < output.size() && name[length]) ++length;
        if (!length || length == output.size()) return false;
        output.fill(0);
        std::copy_n(name, length, output.begin());
        return true;
    }

    bool objectInUse(int object) const {
        for (const auto& [id, replica] : replicas_) {
            (void)id;
            if (replica.object == object) return true;
        }
        return false;
    }

    int findObject(const Vec& origin, const std::array<char, PropModelNameBytes>& model) {
        Query query;
        if (!openQuery(query, origin, {3.f, 3.f, 3.f})) return 0;
        const int count = std::clamp(native<int>(N::GetObjectSetSize, query.objectSet), 0, 512);
        const auto target = nativeVector(origin);
        int bestObject = 0;
        float bestDistance = 2.5f * 2.5f;
        for (int i = 0; i < count; ++i) {
            const int object = native<int>(N::GetIndexedObjectInObjectSet, i, query.objectSet);
            if (!movableProp(object) || objectInUse(object)) continue;
            std::array<char, PropModelNameBytes> objectModel{};
            if (!modelName(object, objectModel) || objectModel != model) continue;
            const auto point = readVector(N::GetObjectPosition, object);
            if (!finite(point)) continue;
            const float distSq = distanceSquared(point, target);
            if (distSq < bestDistance) {
                bestDistance = distSq;
                bestObject = object;
            }
        }
        return bestObject;
    }

    void publish(Actor local, u64 now, UdpSession& network) {
        if (!local || !valid(local) || now < nextScan_) return;
        nextScan_ = now + PropSendIntervalMs;
        const auto center = position(local);
        if (!finite(center)) return;
        Query query;
        const Vec centerVec = vector(center);
        if (!openQuery(query, centerVec, {55.f, 20.f, 55.f})) return;
        const int count = std::clamp(native<int>(N::GetObjectSetSize, query.objectSet), 0, 512);
        std::vector<std::pair<float, PropSnapshot>> nearby;
        nearby.reserve(24);
        for (int i = 0; i < count; ++i) {
            const int object = native<int>(N::GetIndexedObjectInObjectSet, i, query.objectSet);
            if (!movableProp(object)) continue;
            std::array<char, PropModelNameBytes> model{};
            if (!modelName(object, model)) continue;
            const auto point = readVector(N::GetObjectPosition, object);
            const auto rotation = readVector(N::GetObjectOrientation, object);
            if (!finite(point) || !finite(rotation)) continue;
            const auto current = vector(point);
            const auto currentOrientation = vector(rotation);
            const float distance = distanceSquared(point, center);
            const Entity id = static_cast<Entity>(object);
            auto [entry, inserted] = sources_.try_emplace(id);
            auto& source = entry->second;
            if (inserted || source.model != model) {
                source = SourceProp{model, current, currentOrientation, now, 0, false};
                continue;
            }
            source.lastSeen = now;
            const bool positionChanged =
                distanceSquared(point, nativeVector(source.origin)) > 0.0625f;
            bool orientationChanged{};
            for (std::size_t axis = 0; axis < 3; ++axis)
                orientationChanged |= std::abs(std::remainder(
                    currentOrientation[axis] - source.originalOrientation[axis], 360.f)) > 3.f;
            const bool moved = positionChanged || orientationChanged;
            if (!moved && !source.moved && now >= source.restoreUntil) continue;
            PropSnapshot sample{};
            sample.id = id;
            sample.model = source.model;
            sample.origin = source.origin;
            sample.position = moved ? current : source.origin;
            sample.orientation = moved ? currentOrientation : source.originalOrientation;
            if (moved) {
                const auto vel = readVector(N::GetPropVelocity, object);
                if (finite(vel)) sample.velocity = vector(vel);
                sample.flags = 1;
                source.moved = true;
                source.restoreUntil = 0;
            } else {
                source.moved = false;
                if (!source.restoreUntil) source.restoreUntil = now + 2000;
            }
            nearby.emplace_back(distance, sample);
        }
        std::erase_if(sources_, [now](const auto& entry) {
            return now - entry.second.lastSeen > 10000;
        });
        std::sort(nearby.begin(), nearby.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
        std::array<PropSnapshot, 24> samples{};
        const auto countToSend = std::min(samples.size(), nearby.size());
        for (std::size_t i = 0; i < countToSend; ++i) samples[i] = nearby[i].second;
        network.submitProps({samples.data(), countToSend});
    }

    std::unordered_map<Entity, SourceProp> sources_;
    std::unordered_map<Entity, PropReplica> replicas_;
    Layout layout_{};
    u64 nextScan_{};
    u32 generation_{};
};

struct LocalAttachment {
    Actor mount{};
    i16 model{NoMount};
    u16 revision{};
    bool mounted{}, lost{};
    Ride ride{};
    u64 detachedAt{};
    Ejection ejection;

    void observe(Actor local, u64 now, UdpSession& network) {
        ejection.advance(local, now);
        if (!ride.id || lost || (!mounted && now > detachedAt + 650) ||
            !horseMatches(mount, model)) return;
        if (native<BOOL>(N::IsDead, mount) && network.queueEvent(EventKind::MountLost, 0,
                ride.token(), ride.id)) {
            lost = true;
            if (mounted && !falling(local)) ejection = {local, mount, now};
        }
    }

    void impact(const Event& event, Actor local, u64 now, UdpSession& network) {
        if (lost || !ride.matches(event) || !local || native<BOOL>(N::CutscenePlaying) ||
            !horseMatches(mount, model) || (!mounted && now > detachedAt + 650)) return;
        const auto current = riddenBy(local);
        if (current && current != mount) return;
        if (event.kind == EventKind::RiderThrown) {
            if (current && !ejection.rider) ejection = {local, mount, now};
        } else if (event.first) {
            setActorHealthPermille(mount, static_cast<u16>(event.first), true);
        } else {
            killMount(mount);
            observe(local, now, network);
        }
    }
};

std::optional<Sample> capture(Actor actor, Mode mode, LocalAttachment& attachment, u64 now) {
    if (!actor || !valid(actor)) return {};
    const auto entity = mode == Mode::Host ? 1u : 2u;
    const auto pose = capturePose(actor, entity);
    if (!pose) return {};
    Sample sample{};
    sample.pose = *pose;
    // Ped variation sync: the exact model and variation the peer is playing is
    // on the wire, so the replica is not limited to the picker's short list.
    sample.model = static_cast<i16>(native<int>(N::ActorEnum, actor));
    if (!knownModel(sample.model)) return {};
    sample.variation = static_cast<i16>(std::clamp(outfit(actor, sample.model), 0, 63));
    if (native<BOOL>(N::IsDrunk, actor)) sample.activity |= Drunk;
    if (native<BOOL>(N::IsCrouching, actor)) sample.activity |= Crouched;
    if (native<BOOL>(N::IsWeaponDrawn, actor)) sample.activity |= Drawn;
    if (native<BOOL>(N::IsJumping, actor)) sample.activity |= Jumping;
    if (falling(actor)) sample.activity |= Fallen;
    if (native<BOOL>(N::ReloadingNow, actor)) sample.activity |= Reloading;
    if (native<BOOL>(N::PlayingAction, actor, KickAction)) sample.activity |= DoorKick;
    if (native<BOOL>(N::PlayingAction, actor, HatAction)) sample.activity |= HatIdle;
    if (!native<BOOL>(N::IsOnGround, actor)) sample.activity |= Airborne;

    const auto planar = std::hypot(sample.pose.velocityCms[0], sample.pose.velocityCms[2]) * 0.01f;
    if (planar > 3.8f) sample.activity |= Sprinting;

    if (native<BOOL>(N::IsRiding, actor)) {
        const auto mount = native<Actor>(N::GetMount, actor);
        if (!valid(mount)) return {};
        const auto mountModel = static_cast<i16>(native<int>(N::ActorEnum, mount));
        if (!knownModel(mountModel)) return {};
        if (!attachment.mounted || attachment.mount != mount || attachment.model != mountModel) {
            attachment.lost = false;
            attachment.ejection = {};
            if (++attachment.revision == 0) ++attachment.revision;
        }
        attachment.mounted = true;
        attachment.mount = mount;
        attachment.model = mountModel;
        const auto mountPose = capturePose(mount, entity);
        if (!mountPose) return {};
        sample.activity |= Mounted;
        sample.mountModel = mountModel;
        sample.mountId = static_cast<Entity>(mount);
        sample.mountHealth = native<BOOL>(N::IsDead, mount) ? 0 : actorHealthPermille(mount).value_or(1000);
        attachment.ride = {sample.mountId, attachment.revision};
        sample.pose.attachmentRevision = attachment.revision;
        sample.mountPose = *mountPose;
        sample.mountPose.attachmentRevision = attachment.revision;
    } else {
        if (attachment.mounted) attachment.detachedAt = now;
        attachment.mounted = false;
    }
    const auto weapon = native<int>(N::WeaponInHand, actor);
    if (weapon >= 0 && weapon <= 37 && knownWeapon(static_cast<i16>(weapon))) {
        sample.weapon = static_cast<i16>(weapon);
        if (native<BOOL>(N::IsGold, actor, weapon)) sample.pose.flags |= GoldWeapon;
    }
    if (native<BOOL>(N::IsFrozen, actor)) sample.pose.flags |= Frozen;
    const auto camera = native<Cam>(N::Camera);
    const auto mouse = native<BOOL>(N::UsingMouse);
    const auto pad = mouse ? -1 : native<int>(N::PadIndex, actor);
    if ((mouse && native<BOOL>(N::RightMouse)) ||
        (pad >= 0 && native<BOOL>(N::ButtonDown, pad, 0, 0, 0))) sample.pose.flags |= Aiming;
    if (camera) {
        const auto direction = readVector(N::CameraDirection, camera);
        if (finite(direction)) {
            const auto pitch = std::atan2(direction.y, std::hypot(direction.x, direction.z)) / Rad;
            const auto yaw = std::atan2(direction.z, direction.x) / Rad;
            sample.pose.aimYaw = static_cast<i16>(std::lround(std::clamp(yaw, -180.f, 180.f) * 100.f));
            sample.pose.aimPitch = static_cast<i16>(std::lround(std::clamp(pitch, -90.f, 90.f) * 100.f));
        }
    }
    return sample;
}

void nameTag(Actor actor, Actor local, const char* text) {
    if (!valid(actor) || actor == local || native<BOOL>(N::IsPlayer, actor) ||
        native<BOOL>(N::IsDead, actor) || !text || !*text) return;
    if (!native<BOOL>(N::DrawnActor, actor) ||
        !visibleRecently(native<float>(N::GameTime), native<float>(N::OnScreen, actor))) return;
    NativeVector headOut, torsoOut;
    if (!native<int>(N::BonePosition, actor, "head", headOut.data()) ||
        !native<int>(N::BonePosition, actor, "pelvis", torsoOut.data())) return;
    auto head = headOut.result();
    const auto torso = torsoOut.result();
    const auto cam = native<Cam>(N::Camera);
    if (!cam || !finite(head) || !finite(torso) || head.y <= torso.y ||
        distanceSquared(head, torso) > 3.f || distanceSquared(head, position(actor)) > 12.f) return;
    const auto origin = readVector(N::CameraPosition, cam);
    const auto forward = readVector(N::CameraDirection, cam);
    if (!finite(origin) || !finite(forward) || distanceSquared(head, origin) > 65.f * 65.f) return;
    NativeVector hit;
    if (native<BOOL>(N::CameraProbe, hit.data(), Vector2{origin.x, origin.y}, origin.z,
                     Vector2{head.x, head.y}, head.z, local, 6)) {
        const auto obstruction = hit.result();
        if (!finite(obstruction) || distanceSquared(obstruction, head) > 0.35f * 0.35f) return;
    }
    head.y += 0.18f;
    const auto depth = (head.x - origin.x) * forward.x + (head.y - origin.y) * forward.y +
                       (head.z - origin.z) * forward.z;
    if (!(depth > 0.4f)) return;
    float x = NAN, y = NAN;
    NativeVector point(head);
    // This build writes X and Y without setting the native return slot.
    native<void>(N::Project, point.data(), &x, &y);
    NativeVector chest(torso);
    float cx = NAN, cy = NAN;
    native<void>(N::Project, chest.data(), &cx, &cy);
    if (!tagProjection(x, y, cx, cy)) return;
    // A small screen-space gap stays consistent even at arm's length.
    y -= 0.022f;
    const float width = std::clamp(0.014f + 0.008f * static_cast<float>(std::strlen(text)),
                                   0.054f, 0.20f);
    if (!std::isfinite(x) || !std::isfinite(y) || x < width / 2 || x > 1.f - width / 2 ||
        y < 0.02f || y > 0.96f) return;
    drawRect(x, y, width, 0.031f, 18, 19, 21, 174, 0.12f);
    drawText(x, y - 0.013f, text, 255, 246, 224, 255, Droid, NameTagSize, Center);
}

class Gameplay {
public:
    explicit Gameplay(std::filesystem::path game)
        : log_(game / L"RDRCoop.log"), ini_((game / L"RDRCoop.ini").string()) {
        std::array<char, 32> server{};
        GetPrivateProfileStringA("Network", "Server", "127.0.0.1",
                                 server.data(), static_cast<DWORD>(server.size()), ini_.c_str());
        server_ = validSessionAddress(server.data()) ? server.data() : "127.0.0.1";
        std::array<char, PlayerNameBytes> nameBuf{};
        GetPrivateProfileStringA("Player", "Name", "Player",
                                 nameBuf.data(), static_cast<DWORD>(nameBuf.size()), ini_.c_str());
        playerName_ = nameBuf.data()[0] ? nameBuf.data() : "Player";
        network_.setLocalName(playerName_);
        doorSyncEnabled_ = GetPrivateProfileIntA("Sync", "Doors", 1, ini_.c_str()) != 0;
        npcSyncEnabled_ = GetPrivateProfileIntA("Sync", "Npcs", 1, ini_.c_str()) != 0;
        propSyncEnabled_ = GetPrivateProfileIntA("Sync", "Props", 1, ini_.c_str()) != 0;
        if (doorSyncEnabled_) log(log_, "Door sync enabled by RDRCoop.ini");
        if (npcSyncEnabled_) log(log_, "Host-authoritative NPC sync enabled by RDRCoop.ini");
        if (propSyncEnabled_) log(log_, "Host-authoritative prop sync enabled by RDRCoop.ini");
        log(log_, "Activated ScriptHook callback, protocol v%u on target build %lu", unsigned(Version),
            static_cast<unsigned long>(TargetBuild));
    }

    void frame(std::span<const DWORD> keys, u64 now) {
        const Actor local = playerActor();
        const bool cutscene = local && native<BOOL>(N::CutscenePlaying);
        bool paused = native<BOOL>(N::IsPaused) != FALSE;
        // Esc belongs to RDR. Track actual scene lifetime, including controller
        // navigation and submenus, independently of the simulation pause bit.
        const bool menu = local && (native<BOOL>(N::UiActive, "nPauseMenu") ||
            native<BOOL>(N::UiActive, "PauseScene") || native<BOOL>(N::UiActive, "PauseMenuScene"));
        const bool playable = local && !cutscene && !native<BOOL>(N::UiActive, "LoadingScreen") &&
                              !native<BOOL>(N::IsDead, local);
        const bool liveMenu = network_.connected() && playable && menu;
        if (liveMenu && paused) {
            native<void>(N::UnpauseGame);
            paused = native<BOOL>(N::IsPaused) != FALSE;
        }
        const auto action = menuControl_.update(playable ? local : 0, liveMenu,
            playable && (liveMenu || menuControl_.owner) && native<BOOL>(N::Controllable, 0));
        if (action != ControlAction::None)
            native<void>(N::SetControl, 0, BOOL(action == ControlAction::Restore), 0, FALSE);
        if (menu != nativeMenuForInput.exchange(menu, std::memory_order_relaxed))
            log(log_, "Native menu %d, simulation paused %d, control owner %d", menu, paused, menuControl_.owner);
        const bool simulate = local && !cutscene && !paused;
        const bool canPlay = simulate && !menu;
        const auto previous = active_;
        if (local) {
            active_ = characterOf(local);
        } else {
            active_ = NoCharacter;
            requested_ = NoCharacter;
            if (replica_.actor()) replica_.reset();
        }
        if (local) {
            const bool dead = native<BOOL>(N::IsDead, local) != FALSE;
            if (dead && !localDead_ && network_.remote()) network_.queueEvent(EventKind::Died, 0, 0);
            localDead_ = dead;
            if (canPlay && !dead && network_.connected() && network_.remote())
                observeShot(local, 0, shots_, now, network_);
        }
        if (local != lastLocal_ || active_ != previous) {
            if (local != lastLocal_) {
                attachment_ = LocalAttachment{0, NoMount, attachment_.revision};
                doors_.reset();
                npcs_.reset();
                props_.reset();
            }
            lastLocal_ = local;
            if (local) {
                const auto model = native<int>(N::ActorEnum, local);
                log(log_, "Local story actor %d, model %d, outfit %d", local, model, outfit(local, model));
                feedback_.clear();
            }
        }
        if (!menu) {
            for (auto key : keys) handleKey(key, local, canPlay, now);
        }
        if (canPlay) applySelection(local, now);

        syncHealth(local, now);
        if (local && !cutscene && network_.remote()) attachment_.observe(local, now, network_);
        auto sample = local && !cutscene && network_.mode() != Mode::Offline
            ? capture(local, network_.mode(), attachment_, now) : std::nullopt;
        if (sample && sample->mountId && !network_.worldAuthority())
            sample->hostMount = npcs_.hostId(attachment_.mount);
        if (menu && sample) sample->pose.flags &= static_cast<u16>(~Aiming);
        network_.poll(now, sample);
        ingest();
        if (doorSyncEnabled_) {
            doors_.apply(now, network_);
            doors_.scan(local, now, network_);
        } else {
            network_.takeDoors();
        }
        npcs_.update(npcSyncEnabled_, local, replica_.actor(), replica_.mountActor(),
                     now, network_, log_);
        props_.update(propSyncEnabled_, local, now, network_);
        for (const auto& chat : network_.takeChats())
            pushChat(chat.sender.data(), chat.text.data(), now);
        for (const auto& event : network_.takeEvents()) handleEvent(event, local, now);
        applyPendingDamage(local);
        publishWorld(now);
        applyWorld(now);
        if (simulate) {
            render(local, now, !menu);
            replayShots(now);
        }
        if (hud_ && !menu) overlay(local, now);
        if (!menu) renderChat(now);
        menuVisibleForInput.store(hud_, std::memory_order_relaxed);
        addressEditingForInput.store(addressDraft_.has_value(), std::memory_order_relaxed);
        textInputForInput.store(chatOpen_ || nameDraft_.has_value(), std::memory_order_relaxed);
    }

private:
    void cycle(Actor local, bool canPlay, u64 now) {
        if (!local) {
            feedback_ = "Waiting for your Story Mode character.";
            return;
        }
        if (!canPlay) {
            feedback_ = "Resume gameplay to change character.";
            return;
        }
        if (native<BOOL>(N::IsRiding, local)) {
            feedback_ = "Dismount before changing character.";
            return;
        }
        requested_ = requested_ == NoCharacter
            ? (active_ == NoCharacter ? 0 : (active_ + 1) % Characters.size())
            : (requested_ + 1) % Characters.size();
        requestedAt_ = now;
        switched_ = false;
        feedback_.clear();
        const auto& choice = Characters[requested_];
        native<void>(N::RequestActor, choice.model, TRUE, FALSE);
        log(log_, "Selected %s (%d / %d)", choice.name, choice.model, choice.outfit);
    }

    void beginAddressEdit() {
        row_ = 0;
        addressDraft_ = server_;
        replaceAddress_ = true;
        feedback_.clear();
    }

    void editAddress(DWORD key) {
        auto& draft = *addressDraft_;
        if (key == VK_RETURN) {
            if (!validSessionAddress(draft.c_str())) {
                feedback_ = "Enter a valid LAN, Radmin, or localhost IPv4 address.";
                replaceAddress_ = true;
                return;
            }
            if (draft != server_ && network_.mode() != Mode::Offline) network_.close();
            server_ = draft;
            WritePrivateProfileStringA("Network", "Server", server_.c_str(), ini_.c_str());
            addressDraft_.reset();
            feedback_.clear();
            row_ = 1;
            return;
        }
        if (key == VK_BACK) {
            if (replaceAddress_) draft.clear();
            else if (!draft.empty()) draft.pop_back();
        } else {
            char character{};
            if (key >= '0' && key <= '9') character = static_cast<char>(key);
            else if (key >= VK_NUMPAD0 && key <= VK_NUMPAD9)
                character = static_cast<char>('0' + key - VK_NUMPAD0);
            else if (key == VK_DECIMAL || key == VK_OEM_PERIOD) character = '.';
            if (!character) return;
            if (replaceAddress_) draft.clear();
            if (draft.size() < 15) draft.push_back(character);
        }
        replaceAddress_ = false;
        feedback_.clear();
    }

    static char asciiFromKey(DWORD key) {
        BYTE state[256]{};
        if (!GetKeyboardState(state)) return 0;
        WORD ch{};
        const UINT scan = MapVirtualKeyW(key, MAPVK_VK_TO_VSC);
        if (ToAscii(key, scan, state, &ch, 0) != 1) return 0;
        const char ascii = static_cast<char>(ch & 0xff);
        return (ascii >= 32 && ascii <= 126) ? ascii : 0;
    }

    void beginNameEdit() {
        row_ = 3;
        nameDraft_ = playerName_;
        replaceName_ = true;
        feedback_.clear();
    }

    void editName(DWORD key) {
        auto& draft = *nameDraft_;
        if (key == VK_RETURN) {
            if (draft.empty()) {
                feedback_ = "Enter a non-empty player name.";
                replaceName_ = true;
                return;
            }
            playerName_ = draft;
            WritePrivateProfileStringA("Player", "Name", playerName_.c_str(), ini_.c_str());
            network_.setLocalName(playerName_);
            nameDraft_.reset();
            feedback_.clear();
            return;
        }
        if (key == VK_BACK) {
            if (replaceName_) draft.clear();
            else if (!draft.empty()) draft.pop_back();
        } else if (const char c = asciiFromKey(key)) {
            if (replaceName_) draft.clear();
            if (draft.size() < PlayerNameBytes - 1) draft.push_back(c);
        } else {
            return;
        }
        replaceName_ = false;
        feedback_.clear();
    }

    void pushChat(const char* sender, const char* text, u64 now) {
        if (!sender || !sender[0] || !text || !text[0]) return;
        chatLog_.push_back({sender, text, now});
        if (chatLog_.size() > 6) chatLog_.erase(chatLog_.begin());
    }

    void editChat(DWORD key, u64 now) {
        if (key == VK_RETURN) {
            if (!chatDraft_.empty()) {
                network_.sendChat(chatDraft_);
                pushChat(playerName_.c_str(), chatDraft_.c_str(), now);
            }
            chatOpen_ = false;
            chatDraft_.clear();
            return;
        }
        if (key == VK_BACK) {
            if (!chatDraft_.empty()) chatDraft_.pop_back();
            return;
        }
        if (const char c = asciiFromKey(key)) {
            if (chatDraft_.size() < ChatTextBytes - 1) chatDraft_.push_back(c);
        }
    }

    void handleKey(DWORD key, Actor local, bool canPlay, u64 now) {
        // Escape always returns to gameplay, even from a nested editor.
        // Never pair it with SET_PLAYER_CONTROL or an open/close toggle.
        if (key == VK_ESCAPE) {
            chatOpen_ = hud_ = false;
            chatDraft_.clear();
            nameDraft_.reset();
            addressDraft_.reset();
            feedback_.clear();
            return;
        }
        if (chatOpen_) { editChat(key, now); return; }
        if (key == VK_F9) {
            hud_ = !hud_;
            if (!hud_) {
                addressDraft_.reset();
                nameDraft_.reset();
                feedback_.clear();
            }
            return;
        }
        if (key == VK_OEM_2 && !hud_ && canPlay) {
            chatOpen_ = true;
            chatDraft_.clear();
            return;
        }
        if (key == VK_F11) { hud_ = true; nameDraft_.reset(); beginAddressEdit(); return; }
        if (hud_ && addressDraft_) { editAddress(key); return; }
        if (hud_ && nameDraft_) { editName(key); return; }
        if (key == VK_F12) { cycle(local, canPlay, now); return; }
        if (!hud_) return;
        if (key == VK_UP || key == VK_DOWN || key == VK_TAB) {
            row_ = (row_ + (key == VK_UP ? 3 : 1)) % 4;
        } else if (key == VK_RETURN) {
            if (row_ == 0) beginAddressEdit();
            else if (row_ == 1) toggleJoin();
            else if (row_ == 2) cycle(local, canPlay, now);
            else beginNameEdit();
        }
    }

    void toggleJoin() {
        if (network_.mode() == Mode::Offline && !validSessionAddress(server_.c_str())) {
            beginAddressEdit();
            feedback_ = "Enter a localhost, LAN or Radmin IPv4 address.";
            return;
        }
        feedback_.clear();
        if (network_.mode() != Mode::Offline) network_.close();
        else if (network_.open(Mode::Guest, server_.c_str())) {
            log(log_, "Connecting %s:%hu", server_.c_str(), Port);
        } else {
            log(log_, "Winsock error %d for %s:%hu", network_.error(), server_.c_str(), Port);
            feedback_ = "Could not open UDP socket.";
        }
        replica_.reset();
        history_ = {};
        timeline_ = {};
        mountHistory_ = {};
        doors_.reset();
        npcs_.reset();
        props_.reset();
        serial_.reset();
        lastConnected_ = false;
        generation_ = network_.generation();
        resetReactions();
        remoteHealth_.reset();
        remoteHealthPending_ = false;
        pendingDamage_.reset();
        localHealthKnown_ = false;
    }

    void applySelection(Actor local, u64 now) {
        if (requested_ == NoCharacter) return;
        const auto& choice = Characters[requested_];
        if (active_ == requested_) {
            log(log_, "Local selection confirmed: %s (%d / %d), handle %d",
                choice.name, choice.model, choice.outfit, local);
            requested_ = NoCharacter;
        } else if (now - requestedAt_ > StreamTimeout) {
            log(log_, "Local selection did not take: %s; game reports model %d outfit %d",
                choice.name, native<int>(N::ActorEnum, local),
                native<int>(N::ActorVariation, local));
            feedback_ = "Character change did not complete.";
            requested_ = NoCharacter;
        } else if (!switched_ && native<BOOL>(N::ActorLoaded, choice.model, 0)) {
            switched_ = true;
            const int current = native<int>(N::ActorEnum, local);
            // The PC native DB declares both SWITCH_PLAYER_TO_ENUM slots as ints.
            if (current != choice.model)
                native<void>(N::SwitchPlayer, choice.model, choice.outfit);
            else
                native<void>(N::SetVariation, local, choice.outfit);
        }
    }

    void resetReactions() {
        attachment_.ejection = {};
        pendingShots_.clear();
        shots_ = {};
        nextFall_ = 0;
        appliedWeather_ = -1;
        nextWorldSend_ = nextWorldApply_ = weatherRecheck_ = 0;
    }

    void replayShots(u64 now) {
        const auto tick = network_.playoutTick(now);
        std::erase_if(pendingShots_, [&](const PendingShot& p) {
            if (now - p.at > 500) return true;
            if (!network_.remote()) return false;
            if (newer(p.event.tick + (p.event.source ? 2u : 0u), tick)) return false;
            if (tick - p.event.tick > 15) return true;
            if (p.event.source) return npcs_.replayShot(p.event, now);
            return replica_.replayShot(p.event, now);
        });
    }

    void handleEvent(const Event& event, Actor local, u64 now) {
        switch (event.kind) {
            case EventKind::MountHit:
            case EventKind::RiderThrown:
                log(log_, "Ride event %u for %u/%u, health %d, matches %d", unsigned(event.kind),
                    event.source, unsigned(static_cast<u16>(event.second)), int(event.first),
                    attachment_.ride.matches(event));
                attachment_.impact(event, local, now, network_);
                break;
            case EventKind::MountLost:
                replica_.lost({event.source, static_cast<u16>(event.second)}, now);
                break;
            case EventKind::Knockdown:
                if (now >= nextFall_ && local && !native<BOOL>(N::CutscenePlaying)) {
                    nextFall_ = now + 1600;
                    stagger(local);
                }
                break;
            case EventKind::ShotFired:
                if (event.source && (network_.worldAuthority() || !npcSyncEnabled_)) break;
                if (pendingShots_.size() < 64) pendingShots_.push_back({event, now});
                if (event.source) break;
                shotFlash_ = now + 1200;
                if (now >= nextShotLog_) {
                    nextShotLog_ = now + 1000;
                    log(log_, "Peer fired weapon %d", int(event.first));
                }
                break;
            case EventKind::Health:
                if (event.first > 0 && remoteHealth_ && !*remoteHealth_) {
                    replica_.reset();
                    feedback_.clear();
                }
                remoteHealth_ = static_cast<u16>(event.first);
                remoteHealthPending_ = !replica_.applyHealth(*remoteHealth_);
                break;
            case EventKind::Damage:
                if (!setActorHealthPermille(local, static_cast<u16>(event.first), true))
                    pendingDamage_ = std::min(pendingDamage_.value_or(1000),
                                              static_cast<u16>(event.first));
                break;
            case EventKind::Died:
                log(log_, "Peer died");
                feedback_ = "Player 2 is down.";
                remoteHealth_ = u16{0};
                remoteHealthPending_ = !replica_.applyHealth(0);
                break;
            default: break;
        }
    }

    void syncHealth(Actor local, u64 now) {
        if (!network_.connected() || !network_.remote()) {
            localHealthKnown_ = false;
            nextHealthAt_ = 0;
            return;
        }
        const auto health = localDead_ ? std::optional<u16>{u16{0}} : actorHealthPermille(local);
        if (!health || (localHealthKnown_ && *health == localHealth_ && now < nextHealthAt_))
            return;
        if (network_.queueEvent(EventKind::Health, static_cast<i16>(*health), 0)) {
            localHealth_ = *health;
            localHealthKnown_ = true;
            nextHealthAt_ = now + 2000;
        }
    }

    void applyPendingDamage(Actor local) {
        if (pendingDamage_ && setActorHealthPermille(local, *pendingDamage_, true))
            pendingDamage_.reset();
    }

    // The host periodically corrects the guest clock and weather.
    void publishWorld(u64 now) {
        if (!network_.worldAuthority() || !network_.connected() || now < nextWorldSend_)
            return;
        nextWorldSend_ = now + 1000;
        const auto time = native<int>(N::GetTimeOfDay);
        const auto weather = native<int>(N::GetWeather);
        if (time <= 0 || weather < 0 || weather >= 6) return;
        WorldState world{};
        world.timeOfDay = static_cast<u32>(time);
        world.weather = static_cast<u8>(weather);
        network_.submitWorld(world);
    }

    void applyWorld(u64 now) {
        const auto& world = network_.world();
        if (network_.worldAuthority() || !world || now - network_.worldReceivedAt() > 5000 || now < nextWorldApply_) return;
        nextWorldApply_ = now + 1000;
        if (int(world->weather) != appliedWeather_ ||
            (now >= weatherRecheck_ && native<int>(N::GetWeather) != int(world->weather))) {
            weatherRecheck_ = now + 5000;
            native<void>(N::SetWeather, int(world->weather), 3);
            appliedWeather_ = int(world->weather);
            log(log_, "World sync: weather %d", appliedWeather_);
        }
        const int hostMinutes = native<int>(N::TimeMinutes, int(world->timeOfDay));
        const int localMinutes = native<int>(N::TimeMinutes, native<int>(N::GetTimeOfDay));
        if (hostMinutes < 0 || hostMinutes >= 1440 || localMinutes < 0 || localMinutes >= 1440)
            return;
        if (std::abs(std::remainder(float(hostMinutes - localMinutes), 1440.f)) <= 2.f) return;
        native<void>(N::SetTimeOfDay, int(world->timeOfDay));
        log(log_, "World sync: clock %02d:%02d (was %02d:%02d)", hostMinutes / 60,
            hostMinutes % 60, localMinutes / 60, localMinutes % 60);
    }

    void ingest() {
        if (generation_ != network_.generation()) {
            replica_.reset();
            history_ = {};
            timeline_ = {};
            mountHistory_ = {};
            doors_.reset();
            npcs_.reset();
            props_.reset();
            serial_.reset();
            remoteHealth_.reset();
            remoteHealthPending_ = false;
            pendingDamage_.reset();
            localHealthKnown_ = false;
            generation_ = network_.generation();
            resetReactions();
            if (network_.timedOut())
                log(log_, "No server reply from %s:%hu within %llu ms", server_.c_str(),
                    Port, static_cast<unsigned long long>(ConnectTimeoutMs));
        }
        if (network_.connected() != lastConnected_) {
            lastConnected_ = network_.connected();
            log(log_, lastConnected_ ? "Peer connected" : "Peer disconnected or timed out");
        }
        for (const auto& received : network_.takeReceived()) {
            const auto& sample = received.sample;
            if (remoteModel_ != sample.model) {
                timeline_ = {};
                history_ = {};
                mountHistory_ = {};
                remoteModel_ = sample.model;
            }
            remoteVariation_ = sample.variation;
            const auto* previous = timeline_.at(sample.tick);
            const auto body = previous ? reconcileMotion(sample.pose, previous->pose,
                sample.tick - previous->tick) : sample.pose;
            if (history_.push(sample.tick, body)) {
                serial_ = sample.tick;
                if (sample.activity & Mounted)
                    mountHistory_.push(sample.tick, previous && previous->mountId == sample.mountId
                        ? reconcileMotion(sample.mountPose, previous->mountPose, sample.tick - previous->tick)
                        : sample.mountPose, sample.mountModel);
                else
                    mountHistory_.clear();
                timeline_.push(sample);
            }
        }
    }

    void render(Actor local, u64 now, bool showTag) {
        const auto& state = network_.remote();
        if (!state || !serial_ || now - network_.receivedAt() > 900) {
            if (replica_.actor()) replica_.reset();
            return;
        }
        // Render on the peer's own tick with a playout delay, instead of on
        // "time since the last packet arrived" - arrival jitter was what the
        // old 3 m snap threshold existed to hide.
        const auto tick = network_.playoutTick(now);
        const auto fraction = network_.playoutFraction(now);
        const auto step = static_cast<float>(StateSendIntervalMs) / 1000.f;
        auto pose = history_.sample(tick, fraction, step);
        if (!pose) return;
        std::optional<RenderPose> mountPose;
        if (pose->attachmentRevision) {
            mountPose = mountHistory_.sample(tick, fraction, step);
            if (!mountPose) return;
        }
        const std::string remoteTag = (state->pose.flags & TestPartner)
            ? std::string("Test partner") : network_.remoteName();
        const char* tag = remoteTag.c_str();
        const auto* timed = timeline_.at(tick);
        if (!timed) return;
        auto renderedState = *timed;
        if (now - network_.receivedAt() > 170) {
            pose->velocity = {};
            if (mountPose) mountPose->velocity = {};
            renderedState.activity &= static_cast<u16>(~Sprinting);
        }
        if (pose->attachmentRevision) renderedState.activity |= Mounted;
        else renderedState.activity &= static_cast<u16>(~Mounted);
        Actor relayedMount{};
        if (renderedState.mountId) {
            if (!network_.worldAuthority()) relayedMount = npcs_.actorFor(renderedState.mountId);
            else if (renderedState.hostMount) {
                relayedMount = npcs_.borrowedHorse(renderedState.hostMount, renderedState.mountModel, now);
                if (!relayedMount) return; // A stale roster ID cannot authorize a new actor.
            }
        }
        if (remoteHealth_ && !*remoteHealth_) {
            if (replica_.actor() && !valid(replica_.actor())) replica_.reset();
            return;
        }
        const auto previousActor = replica_.actor();
        replica_.update(now, *pose, mountPose ? &*mountPose : nullptr, renderedState,
                        local, relayedMount, position(local), network_, tag, log_);
        if (replica_.actor() && remoteHealth_ &&
            (remoteHealthPending_ || previousActor != replica_.actor()))
            remoteHealthPending_ = !replica_.applyHealth(*remoteHealth_);
        if (showTag && !hud_ && now - network_.receivedAt() < 350)
            nameTag(replica_.actor(), local, tag);
    }

    void overlay(Actor local, u64 now) {
        const bool hasPeer = network_.remote() && now - network_.receivedAt() < 900;
        const bool online = network_.mode() != Mode::Offline;
        const char* status = hasPeer ? "CONNECTED" : network_.connected() ? "WAITING FOR PLAYER DATA" :
            online ? "CONNECTING" : network_.timedOut() ? "NO SERVER REPLY" : "OFFLINE";
        drawRect(0.191f, 0.186f, 0.352f, 0.318f, 17, 18, 22, 221, 0.04f);
        char title[32]{};
        sprintf_s(title, "RDRCoop  v%u", unsigned(Version));
        drawText(0.030f, 0.038f, title, 240, 218, 172, 255, Droid, HudTitleSize, Left);
        char summary[96]{};
        if (hasPeer) {
            sprintf_s(summary, "CONNECTED   Buffer %u ms   Jitter %u ms",
                      network_.bufferMs(), network_.jitterMs());
            status = summary;
        }
        drawText(0.030f, 0.072f, status, 228, 223, 213, 255, Droid, HudBodySize, Left);

        char address[64]{}, character[100]{}, nameRow[64]{}, detail[120]{};
        if (addressDraft_) {
            sprintf_s(address, replaceAddress_ ? "Server IP   [%s]" : "Server IP   %s_",
                      addressDraft_->c_str());
        } else {
            sprintf_s(address, "Server IP   %s", server_.c_str());
        }
        sprintf_s(character, "Change character   %s", local ? characterName(active_) : "Loading");
        if (nameDraft_) {
            sprintf_s(nameRow, replaceName_ ? "Player Name [%s]" : "Player Name %s_",
                      nameDraft_->c_str());
        } else {
            sprintf_s(nameRow, "Player Name %s", playerName_.c_str());
        }
        const std::array<const char*, 4> labels{
            address, online ? "Disconnect" : "Join server", character, nameRow};
        for (std::size_t i = 0; i < labels.size(); ++i) {
            const float y = 0.114f + 0.037f * static_cast<float>(i);
            if (i == row_) drawRect(0.191f, y, 0.329f, 0.033f, 105, 78, 42, 226, 0.08f);
            drawText(0.034f, y - 0.011f, labels[i], 255, 246, 224, 255, Droid, HudBodySize, Left);
        }

        if (requested_ != NoCharacter) {
            sprintf_s(detail, "Loading %s", characterName(requested_));
        } else if (now < shotFlash_) {
            sprintf_s(detail, "%s fired", network_.remoteName().c_str());
        } else if (!feedback_.empty()) {
            sprintf_s(detail, "%s", feedback_.c_str());
        } else if (hasPeer) {
            const bool bot = network_.remote()->pose.flags & TestPartner;
            sprintf_s(detail, "%s: %s", bot ? "Test partner" : network_.remoteName().c_str(),
                      characterLabel(remoteModel_, remoteVariation_));
        } else if (!local) {
            sprintf_s(detail, "Waiting for your Story Mode character.");
        } else if (network_.timedOut()) {
            sprintf_s(detail, "Check the server console and its IP.");
        }
        if (detail[0])
            drawText(0.030f, 0.258f, detail, 240, 218, 172, 255, Droid, HudBodySize, Left);
        drawText(0.030f, 0.303f, addressDraft_ ? "Type IP    Enter  Save    Esc  Cancel" :
                 nameDraft_ ? "Type Name    Enter  Save    Esc  Cancel" :
                 "Up/Down  Select    Enter  Use    /  Chat    F9  Close",
                 230, 230, 230, 255, Droid, 0.020f, Left);
    }

    void renderChat(u64 now) {
        int visible = 0;
        for (const auto& entry : chatLog_) {
            if (chatOpen_ || now - entry.at < 12000) ++visible;
        }
        if (!visible && !chatOpen_) return;
        const float baseY = 0.62f;
        int row = 0;
        for (const auto& entry : chatLog_) {
            if (!chatOpen_ && now - entry.at >= 12000) continue;
            char line[176]{};
            sprintf_s(line, "%s: %s", entry.sender.c_str(), entry.text.c_str());
            const float y = baseY + 0.026f * static_cast<float>(row++);
            drawRect(0.22f, y + 0.011f, 0.40f, 0.024f, 15, 16, 20, 160, 0.04f);
            drawText(0.028f, y, line, 245, 240, 228, 255, Droid, 0.019f, Left);
        }
        if (chatOpen_) {
            const float inputY = baseY + 0.026f * static_cast<float>(row) + 0.008f;
            drawRect(0.22f, inputY + 0.012f, 0.40f, 0.028f, 25, 22, 18, 220, 0.04f);
            char prompt[160]{};
            sprintf_s(prompt, "Say: %s_", chatDraft_.c_str());
            drawText(0.028f, inputY, prompt, 255, 226, 168, 255, Droid, 0.020f, Left);
        }
    }

    struct ChatEntry { std::string sender, text; u64 at{}; };
    std::filesystem::path log_;
    std::string ini_, server_, playerName_{"Player"}, feedback_;
    std::optional<std::string> addressDraft_, nameDraft_;
    std::string chatDraft_;
    std::vector<ChatEntry> chatLog_;
    UdpSession network_;
    Replica replica_;
    MotionHistory history_;
    MotionHistory mountHistory_;
    PlayerTimeline timeline_;
    DoorSynchronizer doors_;
    NpcSynchronizer npcs_;
    PropSynchronizer props_;
    LocalAttachment attachment_;
    MenuControl menuControl_;
    std::optional<u32> serial_;
    Actor lastLocal_{};
    u64 requestedAt_{};
    u32 generation_{};
    u16 active_{NoCharacter}, requested_{NoCharacter};
    i16 remoteModel_{-1}, remoteVariation_{-1};
    std::optional<u16> remoteHealth_;
    std::optional<u16> pendingDamage_;
    u16 localHealth_{1000};
    struct PendingShot { Event event; u64 at; };
    std::deque<PendingShot> pendingShots_;
    ShotDetector shots_;
    u64 nextHealthAt_{}, nextFall_{}, shotFlash_{}, nextShotLog_{};
    bool localDead_{}, localHealthKnown_{}, remoteHealthPending_{};
    bool doorSyncEnabled_{}, npcSyncEnabled_{}, propSyncEnabled_{};
    u64 nextWorldSend_{}, nextWorldApply_{}, weatherRecheck_{};
    int appliedWeather_{-1};
    std::size_t row_{};
    bool hud_{true}, replaceAddress_{true}, replaceName_{true}, chatOpen_{}, switched_{}, lastConnected_{};
};

std::mutex keyMutex;
std::array<DWORD, 32> pendingKeys{};
std::size_t queuedKeys{};
bool menuOwnsKey(DWORD key) {
    if (textInputForInput.load(std::memory_order_relaxed)) return true;
    if (key == VK_F9 || key == VK_F11 || key == VK_F12) return true;
    const bool menuVisible = menuVisibleForInput.load(std::memory_order_relaxed);
    if (key == VK_OEM_2 && !menuVisible) return true;
    if (key == VK_ESCAPE) return menuVisible;
    if (!menuVisible) return false;
    if (key == VK_UP || key == VK_DOWN || key == VK_TAB || key == VK_RETURN) return true;
    if (!addressEditingForInput.load(std::memory_order_relaxed)) return false;
    return key == VK_BACK || (key >= '0' && key <= '9') ||
           (key >= VK_NUMPAD0 && key <= VK_NUMPAD9) ||
           key == VK_DECIMAL || key == VK_OEM_PERIOD;
}

bool queueMenuKey(DWORD key) {
    const std::lock_guard lock(keyMutex);
    if (queuedKeys == pendingKeys.size()) return false;
    pendingKeys[queuedKeys++] = key;
    return true;
}

LRESULT CALLBACK menuKeyboardProc(int code, WPARAM key, LPARAM details) {
    if (code != HC_ACTION || key > 255)
        return CallNextHookEx(nullptr, code, key, details);

    const auto flags = static_cast<ULONG_PTR>(details);
    const auto keyCode = static_cast<std::size_t>(key);
    const bool keyUp = (flags & (ULONG_PTR{1} << 31)) != 0;
    if (keyUp) {
        if (consumedMenuKeys[keyCode].exchange(false, std::memory_order_relaxed)) return 1;
    } else if (!nativeMenuForInput.load(std::memory_order_relaxed) && !(flags & (ULONG_PTR{1} << 29))) {
        const auto virtualKey = static_cast<DWORD>(key);
        const bool menuVisible = menuVisibleForInput.load(std::memory_order_relaxed);
        const bool textInput = textInputForInput.load(std::memory_order_relaxed);
        const bool block = menuVisible || textInput || menuOwnsKey(virtualKey);
        if (block) {
            if ((virtualKey == VK_ESCAPE || virtualKey == VK_F9 || virtualKey == VK_RETURN) &&
                (flags & (ULONG_PTR{1} << 30))) return 1;
            if (menuOwnsKey(virtualKey) && !queueMenuKey(virtualKey))
                return CallNextHookEx(nullptr, code, key, details);
            consumedMenuKeys[keyCode].store(true, std::memory_order_relaxed);
            return 1;
        }
    }
    return CallNextHookEx(nullptr, code, key, details);
}

LRESULT CALLBACK menuMouseProc(int code, WPARAM message, LPARAM details) {
    if (code == HC_ACTION && !nativeMenuForInput.load(std::memory_order_relaxed) &&
        menuVisibleForInput.load(std::memory_order_relaxed)) return 1;
    return CallNextHookEx(nullptr, code, message, details);
}

DWORD updateMenuKeyboardHook() {
    HWND foreground = GetForegroundWindow();
    if (!foreground) return 0;
    DWORD process{};
    const DWORD thread = GetWindowThreadProcessId(foreground, &process);
    if (!thread || process != GetCurrentProcessId()) return 0;
    if (thread != menuKeyboardThread) {
        if (menuKeyboardHook) {
            if (!UnhookWindowsHookEx(menuKeyboardHook)) return GetLastError();
            menuKeyboardHook = nullptr;
        }
        if (menuMouseHook) {
            if (!UnhookWindowsHookEx(menuMouseHook)) return GetLastError();
            menuMouseHook = nullptr;
        }
        menuKeyboardThread = thread;
    }
    if (!pluginModule) return ERROR_MOD_NOT_FOUND;
    if (!menuKeyboardHook) {
        menuKeyboardHook = SetWindowsHookExW(WH_KEYBOARD, menuKeyboardProc, pluginModule, thread);
        if (!menuKeyboardHook) return GetLastError();
    }
    if (!menuMouseHook) {
        menuMouseHook = SetWindowsHookExW(WH_MOUSE, menuMouseProc, pluginModule, thread);
        if (!menuMouseHook) return GetLastError();
    }
    menuKeyboardThread = thread;
    return 0;
}

void scriptMain() {
    wchar_t image[32768]{};
    const DWORD length = GetModuleFileNameW(nullptr, image, static_cast<DWORD>(std::size(image)));
    if (!length || length >= std::size(image)) return;
    const std::filesystem::path path(image);
    const auto root = path.parent_path();
    if (!correctBuild(path)) {
        log(root / L"RDRCoop.log", "Unsupported executable version. Expected 1.0.42.49788435");
        return;
    }
    Gameplay game(root);
    DWORD lastHookError{};
    for (;;) {
        const DWORD hookError = updateMenuKeyboardHook();
        if (hookError != lastHookError) {
            if (hookError)
                log(root / L"RDRCoop.log", "Could not install menu input hook: %lu",
                    static_cast<unsigned long>(hookError));
            lastHookError = hookError;
        }
        std::array<DWORD, pendingKeys.size()> keys{};
        std::size_t count{};
        {
            const std::lock_guard lock(keyMutex);
            count = queuedKeys;
            std::copy_n(pendingKeys.begin(), count, keys.begin());
            queuedKeys = 0;
        }
        game.frame({keys.data(), count}, GetTickCount64());
        WAIT(0);
    }
}
}

BOOL APIENTRY DllMain(HMODULE instance, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        pluginModule = instance;
        scriptRegister(instance, scriptMain);
    } else if (reason == DLL_PROCESS_DETACH && !reserved) {
        if (menuKeyboardHook) UnhookWindowsHookEx(menuKeyboardHook);
        if (menuMouseHook) UnhookWindowsHookEx(menuMouseHook);
        scriptUnregister(instance);
    }
    return TRUE;
}



