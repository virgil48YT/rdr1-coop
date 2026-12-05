#pragma once
#include "coop_session.hpp"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#include <cstring>

namespace coop {
inline bool readableImageRange(const u8* begin, std::size_t length, const void* allocation) {
    for (auto cursor = begin; length != 0;) {
        MEMORY_BASIC_INFORMATION region{};
        if (!VirtualQuery(cursor, &region, sizeof(region)) || region.State != MEM_COMMIT ||
            region.Type != MEM_IMAGE || region.AllocationBase != allocation ||
            (region.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
        const DWORD protection = region.Protect & 0xff;
        if (protection != PAGE_READONLY && protection != PAGE_READWRITE &&
            protection != PAGE_WRITECOPY && protection != PAGE_EXECUTE_READ &&
            protection != PAGE_EXECUTE_READWRITE && protection != PAGE_EXECUTE_WRITECOPY)
            return false;
        const auto start = reinterpret_cast<std::uintptr_t>(region.BaseAddress);
        const auto address = reinterpret_cast<std::uintptr_t>(cursor);
        if (address < start || address - start >= region.RegionSize) return false;
        const auto available = region.RegionSize - (address - start);
        const auto step = available < length ? available : length;
        cursor += step;
        length -= step;
    }
    return true;
}

inline std::optional<std::span<const u8>> executableText(HMODULE module) {
    MODULEINFO info{};
    if (!module || !K32GetModuleInformation(GetCurrentProcess(), module, &info, sizeof(info)))
        return {};
    const auto* base = static_cast<const u8*>(info.lpBaseOfDll);
    const auto inImage = [&](std::size_t rva, std::size_t size) {
        return rva <= info.SizeOfImage && size <= info.SizeOfImage - rva &&
               readableImageRange(base + rva, size, base);
    };

    IMAGE_DOS_HEADER dos{};
    if (!inImage(0, sizeof(dos))) return {};
    std::memcpy(&dos, base, sizeof(dos));
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0) return {};
    const auto pe = static_cast<std::size_t>(dos.e_lfanew);
    IMAGE_NT_HEADERS64 nt{};
    if (!inImage(pe, sizeof(nt))) return {};
    std::memcpy(&nt, base + pe, sizeof(nt));
    if (nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        nt.FileHeader.SizeOfOptionalHeader < sizeof(IMAGE_OPTIONAL_HEADER64)) return {};

    const auto sections = pe + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) +
                          nt.FileHeader.SizeOfOptionalHeader;
    const auto count = nt.FileHeader.NumberOfSections;
    if (count > 96 || !inImage(sections, count * sizeof(IMAGE_SECTION_HEADER))) return {};
    for (unsigned i = 0; i < count; ++i) {
        IMAGE_SECTION_HEADER section{};
        std::memcpy(&section, base + sections + i * sizeof(section), sizeof(section));
        constexpr char textName[8] = ".text";
        if (std::memcmp(section.Name, textName, sizeof(textName)) != 0) continue;
        if (!(section.Characteristics & IMAGE_SCN_MEM_EXECUTE) || !section.Misc.VirtualSize ||
            !inImage(section.VirtualAddress, section.Misc.VirtualSize)) return {};
        return std::span{base + section.VirtualAddress, std::size_t(section.Misc.VirtualSize)};
    }
    return {};
}

inline const u8* resolveMainText(std::span<const PatternByte> bytes) {
    const auto text = executableText(GetModuleHandleW(nullptr));
    if (!text) return nullptr;
    const auto offset = findUnique(*text, bytes);
    return offset ? text->data() + *offset : nullptr;
}
} // namespace coop
