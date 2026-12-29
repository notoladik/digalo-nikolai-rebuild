#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>

using CtorStad = void* (__thiscall*)(void*);
using DtorStad = void  (__thiscall*)(void*);
using LoadStad = int   (__thiscall*)(void*, const char*);
using UnloadStad = void (__thiscall*)(void*);
using GetStadResource = std::uint8_t* (__cdecl*)(std::int32_t, std::int32_t,
                                                  std::int32_t, std::uint8_t*, std::uint32_t);
using LoadStadResource = std::int32_t (__cdecl*)(void*, std::int32_t, std::int32_t,
                                                  std::uint8_t*, std::uint32_t);
using ResolveStad = std::uint8_t* (__cdecl*)(std::int32_t, std::uint32_t,
                                              std::uint32_t, std::int32_t);
using GenericLoad = std::int32_t (__cdecl*)(void*, std::int32_t, std::int32_t,
                                             char*, std::uint32_t);

static void Dump(const char* label, const std::uint8_t* data, std::size_t size) {
    std::printf("%s\n", label);
    const std::size_t limit = (std::min)(size, std::size_t(0x100));
    for (std::size_t offset = 0; offset < limit; offset += 16) {
        std::printf("  %04zx:", offset);
        for (std::size_t i = 0; i < 16 && offset + i < limit; ++i) {
            std::printf(" %02x", data[offset + i]);
        }
        std::putchar('\n');
    }
}

static void Probe(HMODULE module, std::uint8_t* runtime, const char* name) {
    const auto base = reinterpret_cast<std::uintptr_t>(module);
    const auto getResource = reinterpret_cast<GetStadResource>(base + 0xAE80);
    const auto loadResource = reinterpret_cast<LoadStadResource>(base + 0xB440);
    const auto resolve = reinterpret_cast<ResolveStad>(base + 0x8980);
    const auto genericLoad = reinterpret_cast<GenericLoad>(base + 0xB440);

    std::uint8_t mutableName[512] = {};
    std::strncpy(reinterpret_cast<char*>(mutableName), name, sizeof(mutableName) - 1);
    auto* resource = getResource(reinterpret_cast<std::int32_t>(runtime), 0, 2, mutableName, 0);
    if (!resource) {
        std::printf("resource=%s missing\n", name);
        return;
    }
    loadResource(nullptr, reinterpret_cast<std::int32_t>(runtime), 0, resource, 0);
    const auto id = *reinterpret_cast<std::uint32_t*>(resource + 0x10c);
    const auto relative = *reinterpret_cast<std::uint32_t*>(resource + 0x110);
    auto* resolved = resolve(reinterpret_cast<std::int32_t>(runtime), id, relative, 0);
    std::printf("resource=%s id=0x%08x rel=0x%x resolved=%p\n", name, id, relative, resolved);
    if (!resolved) return;
    Dump("raw:", resolved, 0x100);

    // 0x8D850 is the callback passed by the original diphone descriptor
    // loader (FUN_1005ab70) to FUN_1000B440. It is intentionally invoked only
    // in this x86 read-only probe, never by the portable core.
    const auto callback = reinterpret_cast<void*>(base + 0x8D850);
    const int result = genericLoad(callback, reinterpret_cast<std::int32_t>(runtime),
                                   0, reinterpret_cast<char*>(resource), 0);
    std::printf("generic_callback=0x8D850 result=%d\n", result);
    Dump("after:", resolved, 0x100);
}

int main(int argc, char** argv) {
    const char* bank = argc > 1 ? argv[1] : "nicolai16.dat";
    const char* dll = argc > 2 ? argv[2] : "mtsyc32.dll";
    HMODULE module = LoadLibraryA(dll);
    if (!module) {
        std::printf("load dll failed: %lu\n", GetLastError());
        return 1;
    }
    const auto ctor = reinterpret_cast<CtorStad>(GetProcAddress(module, "??0CStadModeInfo@@QAE@XZ"));
    const auto dtor = reinterpret_cast<DtorStad>(GetProcAddress(module, "??1CStadModeInfo@@UAE@XZ"));
    const auto load = reinterpret_cast<LoadStad>(GetProcAddress(module, "?LoadStad@CStadModeInfo@@QAEHPBD@Z"));
    const auto unload = reinterpret_cast<UnloadStad>(GetProcAddress(module, "?UnloadStad@CStadModeInfo@@QAEXXZ"));
    if (!ctor || !dtor || !load || !unload) return 2;
    std::uint8_t object[0x20] = {};
    ctor(object);
    if (load(object, bank) <= 0) return 3;
    auto* runtime = *reinterpret_cast<std::uint8_t**>(object + 4);
    Probe(module, runtime, "c:\\cvswf\\bddson\\diphones\\russian\\nicolai\\dico-psola\\16aci\\nbr16aci.axm");
    Probe(module, runtime, "c:\\cvswf\\bddson\\diphones\\russian\\nicolai\\dico-psola\\16aci\\nbr16aci.seg");
    unload(object);
    dtor(object);
    FreeLibrary(module);
    return 0;
}
