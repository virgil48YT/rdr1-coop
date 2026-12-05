#include "rdr_image.hpp"
#include <main.h>
#include <types.h>
#include "rdr_native_vector.hpp"
#include <cstdio>
#include <cstring>
#include <type_traits>

// ScriptHookRDR SDK import library required. Call only on the registered
// ScriptHook script context. Native argument slots are copied as object bytes.
template<class Return, class... Arg>
Return invoke(UINT64 hash, Arg... args) {
    static_assert((std::is_trivially_copyable_v<Arg> && ...));
    static_assert(((sizeof(Arg) <= sizeof(UINT64)) && ...));
    nativeInit(hash);
    const auto push = [](auto arg) {
        UINT64 slot{};
        std::memcpy(&slot, &arg, sizeof(arg));
        nativePush64(slot);
    };
    (push(args), ...);
    const auto result = nativeCall();
    if constexpr (!std::is_void_v<Return>) {
        static_assert(std::is_trivially_copyable_v<Return> && sizeof(Return) <= sizeof(UINT64));
        Return value{};
        if (result) std::memcpy(&value, result, sizeof(value));
        return value;
    }
}

using namespace coop;
struct StaticSlot {
    int index;
    UINT64 mask;
    unsigned shift;
};
struct MissionBinding {
    const char* script;
    u16 mission;
    StaticSlot checkpoint, stage, objectives;
};

static std::optional<u64> readStatic(const char* script, StaticSlot slot) {
    if (!script || slot.index < 0 || slot.shift >= 64 || !slot.mask) return {};
    const auto* address = getStaticPtr(script, slot.index);
    if (!address) return {};
    return (*address & slot.mask) >> slot.shift;
}

// Called by WorldAdapter::hostMission with an active thread and a verified,
// build-specific binding selected locally. Reacquire statics on every sample.
std::optional<MissionSample> observeMission(const MissionBinding& binding, u32 instance) {
    const auto checkpoint = readStatic(binding.script, binding.checkpoint);
    const auto stage = readStatic(binding.script, binding.stage);
    const auto objectives = readStatic(binding.script, binding.objectives);
    if (!instance || !checkpoint || *checkpoint > 65535 ||
        !stage || *stage > 65535 || !objectives) return {};
    return MissionSample{instance, binding.mission, static_cast<u16>(*checkpoint),
                         static_cast<u16>(*stage), *objectives};
}

static void probe() {
    bool reported = false;
    for (;;) {
        const Actor actor = invoke<Actor>(0xE8CFDD53); // GET_PLAYER_ACTOR on the target PC build
        if (!reported && actor && invoke<BOOL>(0xBA6C3E92, actor)) {
            NativeVector point;
            invoke<void>(0x99BD9D6F, actor, point.data()); // GET_POSITION
            const auto position = point.result();
            char line[160]{};
            sprintf_s(line, "RDRCoop probe actor %d xyz %.3f %.3f %.3f\n",
                      actor, position.x, position.y, position.z);
            OutputDebugStringA(line);
            reported = true;
        }
        scriptWait(reported ? 1000 : 0);
    }
}

BOOL APIENTRY DllMain(HMODULE instance, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) scriptRegister(instance, probe);
    if (reason == DLL_PROCESS_DETACH && !reserved) scriptUnregister(instance);
    return TRUE;
}

