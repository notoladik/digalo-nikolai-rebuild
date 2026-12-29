#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// The original DLL is 32-bit and exports the C++ classes with __thiscall
// methods.  This probe is deliberately read-only: it only calls the original
// constructor, LoadStad and ReadStad, then dumps the returned mode record.

struct GuidWords {
    std::uint32_t value[4];
};

using CtorStad = void* (__thiscall*)(void*);
using DtorStad = void  (__thiscall*)(void*);
using LoadStad = int   (__thiscall*)(void*, const char*);
using ReadStad = int   (__thiscall*)(void*, GuidWords, void*, void*, const char*, int);
using UnloadStad = void (__thiscall*)(void*);

static void DumpBytes(const std::uint8_t* data, std::size_t size) {
    const std::size_t limit = size < 0x400 ? size : 0x400;
    for (std::size_t offset = 0; offset < limit; offset += 16) {
        std::printf("%04zx:", offset);
        for (std::size_t i = 0; i < 16 && offset + i < limit; ++i) {
            std::printf(" %02x", data[offset + i]);
        }
        std::printf("  ");
        for (std::size_t i = 0; i < 16 && offset + i < limit; ++i) {
            const unsigned char c = data[offset + i];
            std::putchar(c >= 32 && c < 127 ? c : '.');
        }
        std::putchar('\n');
    }
}

static void DumpUtf16Strings(const std::uint8_t* data, std::size_t size) {
    for (std::size_t offset = 0; offset + 4 < size; offset += 2) {
        std::size_t end = offset;
        while (end + 1 < size && data[end] != 0 && data[end + 1] == 0 &&
               data[end] >= 32 && data[end] < 127) {
            end += 2;
        }
        if (end - offset < 6) continue;
        std::printf("  utf16@0x%04zx: ", offset);
        for (std::size_t p = offset; p < end; p += 2) {
            std::putchar(static_cast<char>(data[p]));
        }
        std::putchar('\n');
        offset = end;
    }
}

static void DumpStadMap(const std::uint8_t* runtime) {
    if (!runtime) return;
    const auto sourceMode = *reinterpret_cast<const std::int32_t*>(runtime + 0x806ac);
    const auto staticMode = *reinterpret_cast<const std::int32_t*>(runtime + 0x806b4);
    const auto recordCount = *reinterpret_cast<const std::int32_t*>(runtime + 0x8127c);
    const auto records = *reinterpret_cast<const std::uint8_t* const*>(runtime + 0x81270);
    std::printf("stad_runtime source_mode=%d static_mode=%d section_count=%d records=%p\n",
                sourceMode, staticMode, recordCount, records);
    if (!records || recordCount < 0 || recordCount > 64) return;
    for (int index = 0; index < recordCount; ++index) {
        const auto* record = records + index * 0x60;
        const auto id0 = *reinterpret_cast<const std::uint32_t*>(record + 0x4c);
        const auto size0 = *reinterpret_cast<const std::uint32_t*>(record + 0x50);
        const auto id1 = *reinterpret_cast<const std::uint32_t*>(record + 0x54);
        const auto size1 = *reinterpret_cast<const std::uint32_t*>(record + 0x58);
        const auto base0 = *reinterpret_cast<const std::uint8_t* const*>(record + 8);
        const auto base1 = *reinterpret_cast<const std::uint8_t* const*>(record + 0xc);
        std::printf("  section[%d] slot0 id=0x%08x base=%p size=%u; slot1 id=0x%08x base=%p size=%u\n",
                    index, id0, base0, size0, id1, base1, size1);
        const std::uint8_t* bases[2] = {base0, base1};
        for (int baseIndex = 0; baseIndex < 2; ++baseIndex) {
            const auto* base = bases[baseIndex];
            if (!base) continue;
            MEMORY_BASIC_INFORMATION info = {};
            if (VirtualQuery(base, &info, sizeof(info)) == sizeof(info)) {
                const auto allocation = reinterpret_cast<const std::uint8_t*>(info.AllocationBase);
                std::printf("    mapped_allocation=%p relative=0x%zx\n",
                            info.AllocationBase,
                            static_cast<std::size_t>(base - allocation));
            }
        }
    }
}

int main(int argc, char** argv) {
    const char* bank = argc > 1 ? argv[1] : "nicolai16.dat";
    const char* dll = argc > 2 ? argv[2] : "mtsyc32.dll";
    const char* dumpPath = argc > 3 ? argv[3] : nullptr;

    HMODULE module = LoadLibraryA(dll);
    if (!module) {
        std::printf("load dll failed: %lu\n", GetLastError());
        return 1;
    }

    const auto ctor = reinterpret_cast<CtorStad>(GetProcAddress(module, "??0CStadModeInfo@@QAE@XZ"));
    const auto dtor = reinterpret_cast<DtorStad>(GetProcAddress(module, "??1CStadModeInfo@@UAE@XZ"));
    const auto load = reinterpret_cast<LoadStad>(GetProcAddress(module, "?LoadStad@CStadModeInfo@@QAEHPBD@Z"));
    const auto read = reinterpret_cast<ReadStad>(GetProcAddress(module, "?ReadStad@CStadModeInfo@@QAEHU_GUID@@PAUTTSEMODEINFO@@PAUTTSCMDOPT@@PBDH@Z"));
    const auto unload = reinterpret_cast<UnloadStad>(GetProcAddress(module, "?UnloadStad@CStadModeInfo@@QAEXXZ"));
    if (!ctor || !dtor || !load || !read || !unload) {
        std::puts("required CStadModeInfo exports are missing");
        FreeLibrary(module);
        return 2;
    }

    std::uint8_t object[0x20] = {};
    std::uint8_t modes[0xb28 * 8] = {};
    ctor(object);

    const int loaded = load(object, bank);
    std::printf("LoadStad(%s)=%d\n", bank, loaded);
    if (loaded <= 0) {
        dtor(object);
        FreeLibrary(module);
        return 3;
    }

    DumpStadMap(*reinterpret_cast<const std::uint8_t* const*>(object + 4));

    // LoadStad leaves a pointer to the decoded mode table at this+8 and the
    // number of records at this+0xc.  Each internal record is 0x2d4 DWORDs;
    // the first four DWORDs are the mode GUID used by ReadStad.
    auto* table = *reinterpret_cast<std::uint8_t**>(object + 8);
    const auto modeCount = *reinterpret_cast<std::int32_t*>(object + 0xc);
    std::printf("decoded_table=%p mode_count=%d\n", table, modeCount);
    if (!table || modeCount <= 0 || modeCount > 64) {
        dtor(object);
        FreeLibrary(module);
        return 4;
    }
    GuidWords modeGuids[64] = {};
    for (int i = 0; i < modeCount; ++i) {
        const auto* words = reinterpret_cast<const std::uint32_t*>(table + 0xc + i * 0x2d4 * 4);
        std::printf("mode[%d] guid=%08x-%08x-%08x-%08x\n", i, words[0], words[1], words[2], words[3]);
        std::memcpy(modeGuids[i].value, words, sizeof(modeGuids[i].value));
    }

    struct ReferenceHeader {
        std::uint32_t magic;
        std::uint32_t version;
        std::uint32_t recordCount;
        std::uint32_t recordSize;
    };
    FILE* dump = nullptr;
    if (dumpPath) {
        dump = std::fopen(dumpPath, "wb");
        if (!dump) {
            std::printf("cannot create reference dump: %s\n", dumpPath);
            unload(object);
            dtor(object);
            FreeLibrary(module);
            return 5;
        }
        const ReferenceHeader header = {0x31524d54u, 1u,
                                        static_cast<std::uint32_t>(modeCount), 0xb28u};
        std::fwrite(&header, sizeof(header), 1, dump);
    }

    int totalMatches = 0;
    for (int i = 0; i < modeCount; ++i) {
        std::memset(modes, 0, sizeof(modes));
        const int count = read(object, modeGuids[i], modes, nullptr, bank, 1);
        std::printf("ReadStad mode[%d] count=%d record_size=0x%zx\n", i, count, sizeof(modes) / 8);
        if (count > 0) {
            totalMatches += count;
            if (dump) {
                std::fwrite(modes, 0xb28, static_cast<std::size_t>(count), dump);
            }
            DumpUtf16Strings(modes, sizeof(modes) / 8);
            DumpBytes(modes, sizeof(modes) / 8);
        }
    }

    unload(object);
    dtor(object);
    if (dump) {
        std::fclose(dump);
    }
    FreeLibrary(module);
    return totalMatches > 0 ? 0 : 4;
}
