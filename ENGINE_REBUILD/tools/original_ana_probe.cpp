#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

LONG WINAPI CrashFilter(EXCEPTION_POINTERS* exception) {
    const auto code = exception && exception->ExceptionRecord
        ? exception->ExceptionRecord->ExceptionCode : 0u;
    const auto address = exception && exception->ExceptionRecord
        ? exception->ExceptionRecord->ExceptionAddress : nullptr;
    std::fprintf(stderr, "native exception: code=0x%08lX address=%p\n",
                 static_cast<unsigned long>(code), address);
    std::fflush(stderr);
    return EXCEPTION_EXECUTE_HANDLER;
}

using CtorStad = void* (__thiscall*)(void*);
using DtorStad = void (__thiscall*)(void*);
using LoadStad = int (__thiscall*)(void*, const char*);
using UnloadStad = void (__thiscall*)(void*);
using ResolveStad = std::uint8_t* (__cdecl*)(std::int32_t, std::uint32_t,
                                              std::uint32_t, std::int32_t);
using ParseAnaHeader = int (__cdecl*)(std::uint32_t, char*);
using ReleaseAnaHeader = void (__cdecl*)(int);
using DecodeAna = std::uint16_t* (__cdecl*)(std::uint32_t, char*);
using ReleaseAna = void (__cdecl*)(std::uint16_t*, char*);

std::uint16_t ReadU16(const char* data, std::size_t offset) {
    return static_cast<std::uint16_t>(static_cast<unsigned char>(data[offset])) |
           (static_cast<std::uint16_t>(static_cast<unsigned char>(data[offset + 1])) << 8);
}

std::uint32_t ReadU32(const char* data, std::size_t offset) {
    return static_cast<std::uint32_t>(static_cast<unsigned char>(data[offset])) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(data[offset + 1])) << 8) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(data[offset + 2])) << 16) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(data[offset + 3])) << 24);
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3 || argc > 4) {
        std::fprintf(stderr, "usage: original_ana_probe <nicolai16.dat> <mtsyc32.dll> [--unsafe-direct]\n");
        return 2;
    }
    SetUnhandledExceptionFilter(CrashFilter);
    HMODULE module = LoadLibraryA(argv[2]);
    if (!module) {
        std::fprintf(stderr, "LoadLibrary failed: %lu\n", GetLastError());
        return 1;
    }
    const auto base = reinterpret_cast<std::uintptr_t>(module);
    const auto ctor = reinterpret_cast<CtorStad>(GetProcAddress(module, "??0CStadModeInfo@@QAE@XZ"));
    const auto dtor = reinterpret_cast<DtorStad>(GetProcAddress(module, "??1CStadModeInfo@@UAE@XZ"));
    const auto load = reinterpret_cast<LoadStad>(GetProcAddress(module, "?LoadStad@CStadModeInfo@@QAEHPBD@Z"));
    const auto unload = reinterpret_cast<UnloadStad>(GetProcAddress(module, "?UnloadStad@CStadModeInfo@@QAEXXZ"));
    if (!ctor || !dtor || !load || !unload) {
        std::fprintf(stderr, "CStadModeInfo exports are missing\n");
        FreeLibrary(module);
        return 2;
    }
    std::uint8_t stad[0x20] = {};
    ctor(stad);
    const int loaded = load(stad, argv[1]);
    std::printf("LoadStad=%d\n", loaded);
    if (loaded <= 0) {
        dtor(stad);
        FreeLibrary(module);
        return 3;
    }
    auto* runtime = *reinterpret_cast<std::uint8_t**>(stad + 4);
    const auto resolve = reinterpret_cast<ResolveStad>(base + 0x8980);
    auto* ana = resolve(reinterpret_cast<std::int32_t>(runtime), 0xA4F22A56,
                        0x4691C8, 0);
    std::printf("ana=%p\n", ana);
    if (!ana) {
        unload(stad);
        dtor(stad);
        FreeLibrary(module);
        return 4;
    }
    if (argc == 4 && std::strcmp(argv[3], "--header-direct") == 0) {
        char header[0x100] = {};
        const auto parse = reinterpret_cast<ParseAnaHeader>(base + 0x9DDE0);
        const int consumed = parse(reinterpret_cast<std::uint32_t>(ana), header);
        std::printf("header_direct_return=%d control=%u sample_format=%u rate=%u count=%u records_ptr=%p\n",
                    consumed, static_cast<unsigned char>(header[0]),
                    static_cast<unsigned char>(header[1]), ReadU16(header, 0x1C),
                    static_cast<unsigned char>(header[0x1E]),
                    *reinterpret_cast<void**>(header + 0x24));
        // The fixed parser allocates its per-record arrays.  Releasing them
        // here keeps this comparison probe clean without entering 0x9DBE0.
        const auto releaseHeader = reinterpret_cast<ReleaseAnaHeader>(base + 0x9E0B0);
        const auto records = *reinterpret_cast<const std::uint32_t*>(header + 0x24);
        if (records != 0) {
            const auto first = reinterpret_cast<const char*>(records);
            std::printf("first_record flag=0x%02x fixed=%u/%u/%u/%u control=%u "
                        "analysis_ptr=0x%08x aux_selector=%u aux_ptr=0x%08x aux_len=%u\n",
                        static_cast<unsigned char>(first[0]), ReadU16(first, 2),
                        ReadU16(first, 4), ReadU16(first, 6), ReadU16(first, 8),
                        ReadU16(first, 0x18), ReadU32(first, 0x14), ReadU16(first, 0x1a),
                        ReadU32(first, 0x1c), ReadU16(first, 0x20));
        }
        releaseHeader(reinterpret_cast<int>(header));
        unload(stad);
        dtor(stad);
        FreeLibrary(module);
        return consumed > 0 ? 0 : 5;
    }
    if (argc != 4 || std::strcmp(argv[3], "--unsafe-direct") != 0) {
        std::printf("direct_decode=disabled (raw ANA needs the original loader context)\n");
        unload(stad);
        dtor(stad);
        FreeLibrary(module);
        return 0;
    }
    char decoded[0x100] = {};
    const auto decode = reinterpret_cast<DecodeAna>(base + 0x9DBE0);
    const auto release = reinterpret_cast<ReleaseAna>(base + 0x9E090);
    auto* table = decode(reinterpret_cast<std::uint32_t>(ana), decoded);
    std::printf("decoded_table=%p control=%u prefix=%u/%u/%u bits=%u/%u/%u type_hint=%d count=%u rate=%u\n",
                table, static_cast<unsigned char>(decoded[0]),
                static_cast<unsigned char>(decoded[2]), static_cast<unsigned char>(decoded[3]),
                static_cast<unsigned char>(decoded[1]), static_cast<unsigned char>(decoded[4]),
                static_cast<unsigned char>(decoded[5]), static_cast<unsigned char>(decoded[6]),
                static_cast<int>(static_cast<signed char>(decoded[4])),
                static_cast<unsigned char>(decoded[0x1E]), ReadU16(decoded, 0x1C));
    if (table) {
        std::printf("table_words=%u first=%u/%u/%u/%u\n",
                    static_cast<unsigned>(ReadU16(decoded, 0x20)), table[0], table[1],
                    table[2], table[3]);
        release(table, decoded);
    }
    unload(stad);
    dtor(stad);
    FreeLibrary(module);
    return table ? 0 : 5;
}
