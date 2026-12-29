#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>

using CtorStad = void* (__thiscall*)(void*);
using DtorStad = void  (__thiscall*)(void*);
using LoadStad = int   (__thiscall*)(void*, const char*);
using UnloadStad = void (__thiscall*)(void*);

// Internal SycStad routines recovered from decompiled_mtsyc32_dll.c.  They
// are called only for inspection; the probe never modifies the mapped bank.
using GetStadResource = std::uint8_t* (__cdecl*)(std::int32_t runtime,
                                                  std::int32_t slot,
                                                  std::int32_t kind,
                                                  std::uint8_t* name,
                                                  std::uint32_t flags);
using LoadStadResource = std::int32_t (__cdecl*)(void* callback,
                                                  std::int32_t runtime,
                                                  std::int32_t slot,
                                                  std::uint8_t* resource,
                                                  std::uint32_t flags);
using ResolveStad = std::uint8_t* (__cdecl*)(std::int32_t runtime,
                                              std::uint32_t sectionId,
                                              std::uint32_t relativeOffset,
                                              std::int32_t slot);

static void DumpBytes(const std::uint8_t* data, std::size_t size) {
    if (!data) {
        std::puts("  data=null");
        return;
    }
    const std::size_t limit = size < 0x80 ? size : 0x80;
    for (std::size_t offset = 0; offset < limit; offset += 16) {
        std::printf("  %04zx:", offset);
        for (std::size_t i = 0; i < 16 && offset + i < limit; ++i) {
            std::printf(" %02x", data[offset + i]);
        }
        std::putchar('\n');
    }
}

static void ProbeResource(HMODULE module,
                          std::uint8_t* runtime,
                          int slot,
                          const char* name) {
    const auto base = reinterpret_cast<std::uintptr_t>(module);
    const auto getResource = reinterpret_cast<GetStadResource>(base + 0xAE80);
    const auto loadResource = reinterpret_cast<LoadStadResource>(base + 0xB440);
    const auto resolve = reinterpret_cast<ResolveStad>(base + 0x8980);

    std::uint8_t mutableName[512] = {};
    std::strncpy(reinterpret_cast<char*>(mutableName), name, sizeof(mutableName) - 1);
    auto* resource = getResource(reinterpret_cast<std::int32_t>(runtime), slot, 2,
                                 mutableName, 0);
    std::printf("resource slot=%d name=%s object=%p\n", slot, name, resource);
    if (!resource) return;

    const auto sectionId = *reinterpret_cast<const std::uint32_t*>(resource + 0x10c);
    const auto relativeOffset = *reinterpret_cast<const std::uint32_t*>(resource + 0x110);
    const auto parentId = *reinterpret_cast<const std::uint32_t*>(resource + 0x118);
    const auto parentOffset = *reinterpret_cast<const std::uint32_t*>(resource + 0x11c);
    std::printf("  before_load id=0x%08x rel=0x%x parent_id=0x%08x parent_rel=0x%x\n",
                sectionId, relativeOffset, parentId, parentOffset);
    const auto loaded = loadResource(nullptr, reinterpret_cast<std::int32_t>(runtime), slot,
                                     resource, 0);
    std::printf("  load_result=%d\n", loaded);

    const auto loadedId = *reinterpret_cast<const std::uint32_t*>(resource + 0x10c);
    const auto loadedOffset = *reinterpret_cast<const std::uint32_t*>(resource + 0x110);
    const auto loadedParentId = *reinterpret_cast<const std::uint32_t*>(resource + 0x118);
    const auto loadedParentOffset = *reinterpret_cast<const std::uint32_t*>(resource + 0x11c);
    std::printf("  after_load id=0x%08x rel=0x%x parent_id=0x%08x parent_rel=0x%x\n",
                loadedId, loadedOffset, loadedParentId, loadedParentOffset);
    auto* data = resolve(reinterpret_cast<std::int32_t>(runtime), loadedId, loadedOffset, slot);
    std::printf("  resolved=%p\n", data);
    DumpBytes(data, 0x80);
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
    if (!ctor || !dtor || !load || !unload) {
        std::puts("required CStadModeInfo exports are missing");
        FreeLibrary(module);
        return 2;
    }

    std::uint8_t object[0x20] = {};
    ctor(object);
    const int loaded = load(object, bank);
    std::printf("LoadStad(%s)=%d\n", bank, loaded);
    if (loaded <= 0) {
        dtor(object);
        FreeLibrary(module);
        return 3;
    }

    auto* runtime = *reinterpret_cast<std::uint8_t**>(object + 4);
    ProbeResource(module, runtime, 0,
                  "C:\\cvswf\\ref\\data\\tempo-psola\\russian\\nicolai\\16aci\\nbr16aci.dsc");
    ProbeResource(module, runtime, 0,
                  "c:\\cvswf\\bddson\\diphones\\russian\\nicolai\\dico-psola\\16aci\\nbr16aci.axm");
    ProbeResource(module, runtime, 0,
                  "c:\\cvswf\\bddson\\diphones\\russian\\nicolai\\dico-psola\\16aci\\nbr16aci.seg");
    ProbeResource(module, runtime, 0,
                  "c:\\cvswf\\bddson\\diphones\\russian\\nicolai\\dico-psola\\16aci\\nbr16aci.ana");
    ProbeResource(module, runtime, 0,
                  "c:\\cvswf\\bddson\\diphones\\russian\\nicolai\\dico-psola\\nbr.rgl");

    unload(object);
    dtor(object);
    FreeLibrary(module);
    return 0;
}
