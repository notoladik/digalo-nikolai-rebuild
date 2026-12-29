#define NOMINMAX
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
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

static void DumpFields(const char* label, const std::uint8_t* resource) {
    std::printf("%s id=0x%08x rel=0x%x parent=0x%08x parent_rel=0x%x state=0x%08x\n",
                label,
                *reinterpret_cast<const std::uint32_t*>(resource + 0x10c),
                *reinterpret_cast<const std::uint32_t*>(resource + 0x110),
                *reinterpret_cast<const std::uint32_t*>(resource + 0x118),
                *reinterpret_cast<const std::uint32_t*>(resource + 0x11c),
                *reinterpret_cast<const std::uint32_t*>(resource + 0x108));
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const char* bank = argc > 1 ? argv[1] : "nicolai16.dat";
    const char* dll = argc > 2 ? argv[2] : "mtsyc32.dll";
    const char* resourceName = argc > 3
        ? argv[3]
        : "c:\\cvswf\\bddson\\diphones\\russian\\nicolai\\dico-psola\\16aci\\nbr.rgl";
    const std::uintptr_t callbackOffset = argc > 4
        ? std::strtoul(argv[4], nullptr, 0)
        : 0x10f6c0;
    const bool forcePending = argc > 5 && std::strtoul(argv[5], nullptr, 0) != 0;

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
    const int modeCount = load(object, bank);
    std::printf("load=%d callback=0x%Ix resource=%s\n",
                modeCount, callbackOffset, resourceName);
    if (modeCount <= 0) {
        dtor(object);
        FreeLibrary(module);
        return 3;
    }

    auto* runtime = *reinterpret_cast<std::uint8_t**>(object + 4);
    const auto base = reinterpret_cast<std::uintptr_t>(module);
    const auto getResource = reinterpret_cast<GetStadResource>(base + 0xAE80);
    const auto loadResource = reinterpret_cast<LoadStadResource>(base + 0xB440);
    const auto resolve = reinterpret_cast<ResolveStad>(base + 0x8980);
    const auto genericLoad = reinterpret_cast<GenericLoad>(base + 0xB440);

    std::uint8_t mutableName[512] = {};
    std::strncpy(reinterpret_cast<char*>(mutableName), resourceName, sizeof(mutableName) - 1);
    auto* resource = getResource(reinterpret_cast<std::int32_t>(runtime), 0, 2, mutableName, 0);
    if (!resource) {
        std::puts("resource missing");
        unload(object);
        dtor(object);
        FreeLibrary(module);
        return 4;
    }
    DumpFields("before", resource);
    const int loadResult = loadResource(nullptr, reinterpret_cast<std::int32_t>(runtime),
                                        0, resource, 0);
    std::printf("resource_load=%d\n", loadResult);
    DumpFields("after_resource_load", resource);

    auto* resolved = resolve(reinterpret_cast<std::int32_t>(runtime),
                             *reinterpret_cast<std::uint32_t*>(resource + 0x10c),
                             *reinterpret_cast<std::uint32_t*>(resource + 0x110), 0);
    std::printf("resolved=%p\n", resolved);
    if (resolved) {
        std::printf("raw16:");
        for (int i = 0; i < 16; ++i) std::printf(" %02x", resolved[i]);
        std::putchar('\n');
    }

    // FUN_1000B440 only dispatches the supplied callback while the resource
    // is in its pending state (3).  Embedded STAD resources normally arrive
    // in state 2, in which case the loader merely bumps a reference count and
    // never reaches the format-specific callback.  This is an isolated x86
    // probe, so make that transition explicit after recording the original
    // descriptor fields.
    std::uint8_t beforeCallback[0x120] = {};
    DWORD oldProtect = 0;
    void* protectedPage = nullptr;
    if (forcePending) {
        // The descriptor lives in the read-only mapped STAD image.  Make only
        // its containing page writable in this short-lived diagnostic process
        // so the original callback sees the complete native resource object.
        const auto address = reinterpret_cast<std::uintptr_t>(resource + 0x108);
        protectedPage = reinterpret_cast<void*>(address & ~static_cast<std::uintptr_t>(0xfff));
        if (!VirtualProtect(protectedPage, 0x1000, PAGE_READWRITE, &oldProtect)) {
            std::printf("VirtualProtect failed: %lu\n", GetLastError());
            unload(object);
            dtor(object);
            FreeLibrary(module);
            return 5;
        }
        *reinterpret_cast<std::uint32_t*>(resource + 0x108) = 3;
        std::memcpy(beforeCallback, resource, sizeof(beforeCallback));
        std::puts("forced_state=3");
    }
    const auto callback = reinterpret_cast<void*>(base + callbackOffset);
    const int result = genericLoad(callback, reinterpret_cast<std::int32_t>(runtime),
                                   0, reinterpret_cast<char*>(resource), 0);
    std::printf("callback_result=%d\n", result);
    DumpFields("after_callback", resource);
    int changed = 0;
    if (forcePending) {
        for (std::size_t offset = 0; offset < sizeof(beforeCallback); offset += 4) {
            if (std::memcmp(beforeCallback + offset, resource + offset, 4) == 0) continue;
            std::printf("changed +0x%03zx: %02x %02x %02x %02x -> %02x %02x %02x %02x\n",
                        offset,
                        beforeCallback[offset + 0], beforeCallback[offset + 1],
                        beforeCallback[offset + 2], beforeCallback[offset + 3],
                        resource[offset + 0], resource[offset + 1],
                        resource[offset + 2], resource[offset + 3]);
            ++changed;
        }
    }
    std::printf("changed_words=%d\n", changed);
    if (protectedPage) {
        DWORD ignored = 0;
        VirtualProtect(protectedPage, 0x1000, oldProtect, &ignored);
    }
    unload(object);
    dtor(object);
    FreeLibrary(module);
    return result ? 0 : 5;
}
