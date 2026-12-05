// RDRNetProbe.asi - RAGE remnant-networking probe for RDR.exe 1.0.42.49788435
//
// This is a *probe*, not a shim. It attaches to the game's surviving RAGE
// networking classes and records what they actually do at runtime, so the
// stubs in front of GameSpy/console bring-up can be identified from evidence
// instead of guesswork.
//
// Every address below was recovered from the retail binary (RVA, image base
// 0x140000000) and is byte-validated at load. If validation fails the hook is
// skipped and the reason is logged; nothing is patched blind.
//
// Hotkeys:
//   F10 - "host intent": snapshot NetSession/client state and the vtable map
//   F11 - "join intent": snapshot + LAN UDP transport self-test on port 27015
//
// See recon/RAGE_NET_SALVAGE.md for how each address was found.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <tlhelp32.h>

#include <main.h>

#include <MinHook.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

#pragma comment(lib, "ws2_32.lib")

namespace {

// ---------------------------------------------------------------- addresses
// All RVAs are relative to the module base of RDR.exe (1.0.42.49788435).

// .rdata strings (these double as build fingerprints)
constexpr uintptr_t RvaStrSnuSocket      = 0x1cacee0;  // "snuSocket"
constexpr uintptr_t RvaStrNetSession     = 0x1cba0d8;  // "NetSession"
constexpr uintptr_t RvaStrNetClient      = 0x1cba2d8;  // "RdR2NetClient"
constexpr uintptr_t RvaStrGamespy        = 0x1cb0ed0;  // "Gamespy"
constexpr uintptr_t RvaStrClientFmtId    = 0x1cba8b8;  // "RdR2NetClient(<0x%I64x>)"
constexpr uintptr_t RvaStrClientFmtName  = 0x1cba8d8;  // "RdR2NetClient(%s)"
constexpr uintptr_t RvaStrBuildTag       = 0x1e722d8;  // "rdr_v42_pc-49788435_win64_rgsc_..."
constexpr uintptr_t RvaStrSessionLayout  = 0x1cbbc78;  // "NetSesssionLayout"

// Code
constexpr uintptr_t RvaNetSessionName    = 0x49f510;  // lea rax, "NetSession"; ret
constexpr uintptr_t RvaNetSessionDtor    = 0x49f520;  // scalar deleting dtor, sizeof = 0x190
constexpr uintptr_t RvaNetClientFactory  = 0x4b1b20;  // registers/allocates RdR2NetClient (0x1b0)
constexpr uintptr_t RvaNetClientName     = 0x4b04f0;  // formats "RdR2NetClient(%s)"
constexpr uintptr_t RvaSnuAcquire        = 0x42faea;  // call [vtbl+0x80], "snuSocket"
constexpr uintptr_t RvaNetManager        = 0x4a2862;  // 10KB net manager (creates the client)
constexpr uintptr_t RvaClientCreateCall  = 0x4a4f6e;  // call RvaNetClientFactory
constexpr uintptr_t RvaSessionLayoutInit = 0x4714fd;  // builds 0x4c-byte NetSesssionLayout

// Data
// Shared base vtable (61 code slots / 22 distinct) installed by the NetSession
// destroying destructor. It is NOT the leaf class vtable: the destructor only
// restores it during teardown, and 56 other sites install the same table.
constexpr uintptr_t RvaNetSessionBaseVt  = 0x1c82f88;
constexpr uintptr_t RvaSessionLayoutDesc = 0x1c7a580;  // stored at [session+0xc0]
constexpr uintptr_t RvaNetClientGlobal   = 0x2b5b470;  // singleton written by the net manager
constexpr uintptr_t RvaOwnershipNames    = 0x22df960;  // NetObjectManager::*Ownership* name table

// .text extent, used to decide "is this a code pointer"
constexpr uintptr_t TextBegin = 0x1000;
constexpr uintptr_t TextEnd   = 0x104b140;

constexpr uint32_t TargetBuildNumber = 49788435u;
constexpr uint16_t LanPort = 27015;

// ------------------------------------------------------------------- helpers

std::mutex g_logMutex;
std::FILE* g_log = nullptr;
uint8_t* g_base = nullptr;

uintptr_t rva(uintptr_t v) { return v; }
void* at(uintptr_t rvaValue) { return g_base + rvaValue; }
template <class T> T readRva(uintptr_t rvaValue) {
    T value{};
    std::memcpy(&value, at(rvaValue), sizeof(T));
    return value;
}

bool isCode(uintptr_t rvaValue) { return rvaValue >= TextBegin && rvaValue < TextEnd; }

void logf(const char* fmt, ...) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (!g_log) return;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    std::fprintf(g_log, "[%02u:%02u:%02u.%03u] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list args;
    va_start(args, fmt);
    std::vfprintf(g_log, fmt, args);
    va_end(args);
    std::fputc('\n', g_log);
    std::fflush(g_log);
}

void openLog(const wchar_t* directory) {
    std::wstring path(directory);
    path += L"\\RDRNetProbe.log";
    g_log = _wfopen(path.c_str(), L"ab");
}

bool bytesAre(uintptr_t rvaValue, const void* expected, size_t size) {
    return std::memcmp(at(rvaValue), expected, size) == 0;
}

bool stringIs(uintptr_t rvaValue, const char* expected) {
    const size_t n = std::strlen(expected);
    return std::memcmp(at(rvaValue), expected, n) == 0;
}

bool buildTagMatches() {
    const char* tag = static_cast<const char*>(at(RvaStrBuildTag));
    char number[16]{};
    std::snprintf(number, sizeof(number), "%u", TargetBuildNumber);
    return std::strstr(tag, number) != nullptr;
}

// TOOLHELP32 module walk (avoids the psapi dependency).
std::string loadedModulesMatching(const char* const* needles, size_t count,
                                 const char* const* absent) {
    std::string present;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snap != INVALID_HANDLE_VALUE) {
        MODULEENTRY32W me{};
        me.dwSize = sizeof(me);
        if (Module32FirstW(snap, &me)) {
            do {
                char narrow[MAX_PATH * 2]{};
                WideCharToMultiByte(CP_ACP, 0, me.szModule, -1, narrow, sizeof(narrow) - 1, nullptr, nullptr);
                for (size_t i = 0; i < count; ++i) {
                    if (_stricmp(narrow, needles[i]) == 0) {
                        if (!present.empty()) present += ", ";
                        present += narrow;
                    }
                }
            } while (Module32NextW(snap, &me));
        }
        CloseHandle(snap);
    }
    (void)absent;
    return present;
}

// ------------------------------------------------------------------- hooks

using GenericFn = void* (__fastcall*)(void*, void*, void*, void*);
using DtorFn = void* (__fastcall*)(void*, unsigned char);
using NameFn = void* (__fastcall*)(void*, char*, int);

GenericFn g_origClientFactory = nullptr;
NameFn g_origClientName = nullptr;
GenericFn g_origSnuAcquire = nullptr;
DtorFn g_origNetSessionDtor = nullptr;

std::atomic<void*> g_session{nullptr};
std::atomic<int> g_sessionCount{0};
std::atomic<int> g_clientCount{0};
std::atomic<int> g_snuCount{0};
std::atomic<int> g_nameCount{0};

// 0x49f520 is the scalar deleting destructor: it decrements two refcount
// globals, installs the base vtable, clears [this+0xc0] and frees 0x190 bytes
// when flag bit 0 is set. The object is dead on return, so this hook only
// observes -- it never dereferences `self` afterwards.
void* __fastcall hookNetSessionDtor(void* self, unsigned char flag) {
    const int n = ++g_sessionCount;
    uintptr_t vtable = 0;
    void* layoutRequestBefore = nullptr;
    if (self) {
        std::memcpy(&vtable, self, sizeof(vtable));
        std::memcpy(&layoutRequestBefore, static_cast<uint8_t*>(self) + 0xc0,
                    sizeof(layoutRequestBefore));
    }
    logf("NetSession dtor enter #%d this=%p flag=%u vtable-rva=0x%llx [this+0xc0]=%p", n, self,
         static_cast<unsigned>(flag),
         static_cast<unsigned long long>(vtable - reinterpret_cast<uintptr_t>(g_base)),
         layoutRequestBefore);
    g_session.store(self);  // recorded for the log only; never dereferenced later
    void* result = g_origNetSessionDtor(self, flag);
    logf("NetSession dtor exit  #%d (size released 0x190 when flag&1)", n);
    return result;
}

void* __fastcall hookClientFactory(void* a1, void* a2, void* a3, void* a4) {
    const int n = ++g_clientCount;
    logf("RdR2NetClient factory enter #%d args=%p %p %p %p", n, a1, a2, a3, a4);
    void* result = g_origClientFactory(a1, a2, a3, a4);
    logf("RdR2NetClient factory exit #%d -> %p", n, result);
    return result;
}

void* __fastcall hookClientName(void* self, char* buffer, int length) {
    void* result = g_origClientName(self, buffer, length);
    if (++g_nameCount <= 64 && buffer)
        logf("RdR2NetClient name \"%.96s\" (self=%p)", buffer, self);
    return result;
}

void* __fastcall hookSnuAcquire(void* a1, void* a2, void* a3, void* a4) {
    const int n = ++g_snuCount;
    logf("snuSocket module lookup enter #%d this=%p (iface slot +0x80)", n, a1);
    void* result = g_origSnuAcquire(a1, a2, a3, a4);
    logf("snuSocket module lookup exit  #%d -> %p%s", n, result,
         result ? "" : " (NULL: snu/socket backend not present)");
    return result;
}

// --------------------------------------------------------------- inspection

void dumpVTable(const char* label, uintptr_t vtableRva, int maxSlots) {
    logf("%s vtable @rva 0x%llx:", label, static_cast<unsigned long long>(vtableRva));
    int code = 0;
    for (int i = 0; i < maxSlots; ++i) {
        const uintptr_t slot = readRva<uintptr_t>(vtableRva + static_cast<uintptr_t>(i) * 8);
        const uintptr_t slotRva = slot - reinterpret_cast<uintptr_t>(g_base);
        if (!isCode(slotRva)) {
            logf("  [%02d] non-code 0x%llx -> stop", i, static_cast<unsigned long long>(slot));
            break;
        }
        logf("  [%02d] rva 0x%llx", i, static_cast<unsigned long long>(slotRva));
        ++code;
    }
    logf("%s vtable: %d code slots", label, code);
}

// LAN transport self-test. This exercises the probe's own UDP path so the
// session snapshot says whether a LAN socket is even usable in this process.
bool lanSelfTest(uint16_t port, std::string& detail) {
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        detail = "WSAStartup failed";
        return false;
    }
    SOCKET sock = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock == INVALID_SOCKET) {
        detail = "socket() failed";
        WSACleanup();
        return false;
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::bind(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        detail = "bind 127.0.0.1:" + std::to_string(port) + " failed (port busy?)";
        closesocket(sock);
        WSACleanup();
        return false;
    }
    const char payload[] = "RDRNetProbe/1";
    if (::sendto(sock, payload, sizeof(payload), 0, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) ==
        SOCKET_ERROR) {
        detail = "sendto failed";
        closesocket(sock);
        WSACleanup();
        return false;
    }
    fd_set set{};
    FD_ZERO(&set);
    FD_SET(sock, &set);
    timeval timeout{0, 250000};
    char buffer[64]{};
    const int ready = ::select(0, &set, nullptr, nullptr, &timeout);
    bool ok = false;
    if (ready > 0) {
        const int got = ::recvfrom(sock, buffer, sizeof(buffer) - 1, 0, nullptr, nullptr);
        ok = got > 0 && std::memcmp(buffer, "RDRNetProbe/1", 13) == 0;
        detail = ok ? "loopback datagram round-trip OK" : "loopback datagram mismatch";
    } else {
        detail = "no loopback datagram within 250ms";
    }
    closesocket(sock);
    WSACleanup();
    return ok;
}

void snapshot(const char* tag) {
    logf("================ %s snapshot ================", tag);

    void* client = readRva<void*>(RvaNetClientGlobal);
    logf("net client singleton [rva 0x%llx] = %p%s", static_cast<unsigned long long>(RvaNetClientGlobal),
         client, client ? "" : " (null: RAGE net stack has not brought a client up)");
    logf("session teardowns=%d clients=%d name-queries=%d snu-lookups=%d",
         g_sessionCount.load(), g_clientCount.load(), g_nameCount.load(), g_snuCount.load());

    void* teardown = g_session.load();
    if (!teardown) {
        logf("no NetSession teardown observed yet (session stack idle)");
    } else {
        logf("last NetSession teardown at %p; object is freed, not dumped", teardown);
    }

            dumpVTable("shared-base", RvaNetSessionBaseVt, 96);

    // The layout descriptor's first three qwords are the only entries that are
    // not ASCII: a function pointer followed by two data pointers.
    for (int i = 0; i < 3; ++i) {
        const uintptr_t slot = readRva<uintptr_t>(RvaSessionLayoutDesc + static_cast<uintptr_t>(i) * 8);
        const uintptr_t slotRva = slot - reinterpret_cast<uintptr_t>(g_base);
        logf("layout descriptor [%d] = 0x%llx (rva 0x%llx, %s)", i,
             static_cast<unsigned long long>(slot), static_cast<unsigned long long>(slotRva),
             isCode(slotRva) ? "code" : "data");
    }

    const char* const netModules[] = {"rgsc.exe", "rgsc.dll", "socialclub.dll", "RDRNet.dll",
                                      "steam_api64.dll", "steamclient64.dll", "winhttp.dll",
                                      "ws2_32.dll"};
    const std::string modules = loadedModulesMatching(netModules, 8, nullptr);
    logf("net-relevant modules loaded: %s", modules.empty() ? "(none)" : modules.c_str());
    logf("==============================================");
}

// ------------------------------------------------------------------ bootstrap

void installHooks() {
    if (!buildTagMatches()) {
        logf("build tag check failed at rva 0x%llx; refusing to hook",
             static_cast<unsigned long long>(RvaStrBuildTag));
        return;
    }
    const char* const anchors[] = {"snuSocket", "NetSession", "RdR2NetClient", "Gamespy", "NetSesssionLayout"};
    const uintptr_t anchorRvas[] = {RvaStrSnuSocket, RvaStrNetSession, RvaStrNetClient, RvaStrGamespy,
                                    RvaStrSessionLayout};
    for (int i = 0; i < 5; ++i)
        logf("anchor \"%s\" @rva 0x%llx : %s", anchors[i],
             static_cast<unsigned long long>(anchorRvas[i]),
             stringIs(anchorRvas[i], anchors[i]) ? "ok" : "MISMATCH");

    if (MH_Initialize() != MH_OK) {
        logf("MinHook initialization failed");
        return;
    }

    struct Target {
        const char* name;
        uintptr_t rvaValue;
        const char* prologue;
        size_t prologueLength;
        void* detour;
        void** trampoline;
    };
    // Prologues are the first instruction(s) observed in this exact build.
    const char ctorPrologue[] = {0x40, 0x53, 0x48, static_cast<char>(0x83), static_cast<char>(0xEC)};
    const char factoryPrologue[] = {0x48, static_cast<char>(0x89), 0x5C, 0x24, 0x08};
    const char namePrologue[] = {0x48, static_cast<char>(0x89), 0x5C, 0x24, 0x10};
    const char snuPrologue[] = {0x48, static_cast<char>(0x8B), 0x01};

    const Target targets[] = {
        {"NetSession::~NetSession", RvaNetSessionDtor, ctorPrologue, sizeof(ctorPrologue),
         reinterpret_cast<void*>(&hookNetSessionDtor), reinterpret_cast<void**>(&g_origNetSessionDtor)},
        {"RdR2NetClient::factory", RvaNetClientFactory, factoryPrologue, sizeof(factoryPrologue),
         reinterpret_cast<void*>(&hookClientFactory), reinterpret_cast<void**>(&g_origClientFactory)},
        {"RdR2NetClient::name", RvaNetClientName, namePrologue, sizeof(namePrologue),
         reinterpret_cast<void*>(&hookClientName), reinterpret_cast<void**>(&g_origClientName)},
        {"snuSocket::acquire", RvaSnuAcquire, snuPrologue, sizeof(snuPrologue),
         reinterpret_cast<void*>(&hookSnuAcquire), reinterpret_cast<void**>(&g_origSnuAcquire)},
    };

    for (const auto& target : targets) {
        if (!bytesAre(target.rvaValue, target.prologue, target.prologueLength)) {
            logf("SKIP %s: prologue mismatch at rva 0x%llx", target.name,
                 static_cast<unsigned long long>(target.rvaValue));
            continue;
        }
        void* address = at(target.rvaValue);
        if (MH_CreateHook(address, target.detour, target.trampoline) != MH_OK) {
            logf("SKIP %s: MH_CreateHook failed", target.name);
            continue;
        }
        if (MH_EnableHook(address) != MH_OK) {
            logf("SKIP %s: MH_EnableHook failed", target.name);
            continue;
        }
        logf("HOOK %s @rva 0x%llx (%p)", target.name, static_cast<unsigned long long>(target.rvaValue),
             address);
    }
}

std::atomic<int> g_pending{0};  // 1 = host intent, 2 = join intent

void keyHandler(DWORD key, WORD, BYTE, BOOL, BOOL alt, BOOL before, BOOL up) {
    if (alt || before || up) return;
    if (key == VK_F10) g_pending.store(1);
    else if (key == VK_F11) g_pending.store(2);
}

void frame() {
    const int request = g_pending.exchange(0);
    if (request == 1) {
        snapshot("F10 HOST");
    } else if (request == 2) {
        std::string detail;
        const bool ok = lanSelfTest(LanPort, detail);
        logf("F11 JOIN: LAN UDP %s on port %u", ok ? "OK" : "FAILED", LanPort);
        logf("F11 JOIN: %s", detail.c_str());
        snapshot("F11 JOIN");
    }
}

void scriptMain() {
    for (;;) {
        frame();
        WAIT(0);
    }
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE instance, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);
        g_base = reinterpret_cast<uint8_t*>(GetModuleHandleW(L"RDR.exe"));
        if (!g_base) g_base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));

        wchar_t path[MAX_PATH]{};
        GetModuleFileNameW(nullptr, path, MAX_PATH);
        std::wstring directory(path);
        const size_t slash = directory.find_last_of(L"\\/");
        if (slash != std::wstring::npos) directory.resize(slash);
        openLog(directory.c_str());

        logf("RDRNetProbe attaching: RDR.exe base=%p", g_base);
        logf("target build %u (expects 1.0.42.%u)", TargetBuildNumber, TargetBuildNumber);
        installHooks();
        logf("F10 = host intent, F11 = join intent");

        scriptRegister(instance, scriptMain);
        keyboardHandlerRegister(keyHandler);
    } else if (reason == DLL_PROCESS_DETACH && !reserved) {
        keyboardHandlerUnregister(keyHandler);
        scriptUnregister(instance);
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
        std::lock_guard<std::mutex> lock(g_logMutex);
        if (g_log) {
            std::fclose(g_log);
            g_log = nullptr;
        }
    }
    return TRUE;
}
