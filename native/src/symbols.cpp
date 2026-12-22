// Symbol resolver for libart.so, required by LSPlant (InitInfo::art_symbol_resolver /
// art_symbol_prefix_resolver).
//
// Lookup order: exported symbols via dlsym, then the full symbol table. Release ART builds
// strip .symtab and only ship it xz-compressed in .gnu_debugdata (MiniDebugInfo), so that
// section is decompressed on demand. Nothing is indexed: the (small) table is scanned per
// query and ReleaseArtSymbols() frees the buffers as soon as LSPlant is initialised.
#include <dlfcn.h>
#include <elf.h>
#include <fcntl.h>
#include <link.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include <android/log.h>

#define XZ_USE_CRC64
extern "C" {
#include "xz.h"
}

#define LOG_TAG "DisableFlagSecure"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace {

struct ArtLibInfo {
    uintptr_t loadBias = 0;
    char path[512] = {};
};

bool FindArtLib(ArtLibInfo *out) {
    auto cb = [](struct dl_phdr_info *info, size_t, void *data) -> int {
        if (info->dlpi_name && strstr(info->dlpi_name, "libart.so")) {
            auto *o = static_cast<ArtLibInfo *>(data);
            o->loadBias = static_cast<uintptr_t>(info->dlpi_addr);
            strncpy(o->path, info->dlpi_name, sizeof(o->path) - 1);
            return 1;
        }
        return 0;
    };
    dl_iterate_phdr(cb, out);
    return out->path[0] != '\0';
}

bool DecompressXz(const uint8_t *in, size_t inSize, std::vector<uint8_t> *out) {
    xz_crc32_init();
    xz_crc64_init();
    struct xz_dec *dec = xz_dec_init(XZ_DYNALLOC, 1u << 26);
    if (!dec) return false;
    out->resize(inSize * 8 + (1u << 20));
    struct xz_buf buf{};
    buf.in = in;
    buf.in_size = inSize;
    buf.out = out->data();
    buf.out_size = out->size();
    enum xz_ret ret;
    while (true) {
        ret = xz_dec_run(dec, &buf);
        if (ret == XZ_OK && buf.out_pos == buf.out_size) {
            out->resize(out->size() * 2);
            buf.out = out->data();
            buf.out_size = out->size();
            continue;
        }
        break;
    }
    xz_dec_end(dec);
    if (ret != XZ_STREAM_END) {
        LOGE("xz decompress of .gnu_debugdata failed (ret=%d)", static_cast<int>(ret));
        return false;
    }
    out->resize(buf.out_pos);
    return true;
}

// A symbol table located inside an in-memory ELF image.
template <typename Sym>
struct Table {
    const Sym *syms = nullptr;
    size_t count = 0;
    const char *str = nullptr;
    size_t strSize = 0;
};

// Finds .symtab (preferred) or .dynsym. Bounds-checked: returns false if absent.
template <typename Ehdr, typename Shdr, typename Sym>
bool FindTable(const uint8_t *base, size_t size, Table<Sym> *out) {
    if (size < sizeof(Ehdr)) return false;
    auto *ehdr = reinterpret_cast<const Ehdr *>(base);
    if (memcmp(ehdr->e_ident, ELFMAG, SELFMAG) != 0) return false;
    if (ehdr->e_shoff == 0 || ehdr->e_shentsize != sizeof(Shdr)) return false;
    if (ehdr->e_shoff + static_cast<size_t>(ehdr->e_shnum) * sizeof(Shdr) > size) return false;
    auto *sh = reinterpret_cast<const Shdr *>(base + ehdr->e_shoff);
    for (uint32_t want : {static_cast<uint32_t>(SHT_SYMTAB), static_cast<uint32_t>(SHT_DYNSYM)}) {
        for (int i = 0; i < ehdr->e_shnum; i++) {
            if (sh[i].sh_type != want || sh[i].sh_link >= ehdr->e_shnum) continue;
            const Shdr &st = sh[sh[i].sh_link];
            if (sh[i].sh_offset + sh[i].sh_size > size || st.sh_offset + st.sh_size > size) continue;
            out->syms = reinterpret_cast<const Sym *>(base + sh[i].sh_offset);
            out->count = sh[i].sh_size / sizeof(Sym);
            out->str = reinterpret_cast<const char *>(base + st.sh_offset);
            out->strSize = st.sh_size;
            return true;
        }
    }
    return false;
}

// Locates the xz stream in .gnu_debugdata, if the image has one.
template <typename Ehdr, typename Shdr>
bool FindDebugData(const uint8_t *base, size_t size, const uint8_t **data, size_t *len) {
    auto *ehdr = reinterpret_cast<const Ehdr *>(base);
    if (ehdr->e_shoff == 0 || ehdr->e_shstrndx >= ehdr->e_shnum) return false;
    auto *sh = reinterpret_cast<const Shdr *>(base + ehdr->e_shoff);
    const Shdr &names = sh[ehdr->e_shstrndx];
    if (names.sh_offset + names.sh_size > size) return false;
    const char *shstr = reinterpret_cast<const char *>(base + names.sh_offset);
    for (int i = 0; i < ehdr->e_shnum; i++) {
        if (sh[i].sh_name >= names.sh_size) continue;
        if (strcmp(shstr + sh[i].sh_name, ".gnu_debugdata") != 0) continue;
        if (sh[i].sh_offset + sh[i].sh_size > size) return false;
        *data = base + sh[i].sh_offset;
        *len = static_cast<size_t>(sh[i].sh_size);
        return true;
    }
    return false;
}

template <typename Sym>
void *Lookup(const Table<Sym> &t, uintptr_t bias, std::string_view key, bool prefix) {
    for (size_t i = 0; i < t.count; i++) {
        const Sym &s = t.syms[i];
        if (s.st_shndx == SHN_UNDEF || s.st_value == 0 || s.st_name >= t.strSize) continue;
        const char *name = t.str + s.st_name;
        bool hit = prefix ? strncmp(name, key.data(), key.size()) == 0
                          : (name[0] == key[0] && strncmp(name, key.data(), key.size()) == 0 &&
                             name[key.size()] == '\0');
        if (hit) return reinterpret_cast<void *>(bias + static_cast<uintptr_t>(s.st_value));
    }
    return nullptr;
}

struct Loaded {
    bool tried = false;
    bool is64 = false;
    uintptr_t bias = 0;
    uint8_t *map = nullptr;  // mmap of libart.so, when symbols are read from the file itself
    size_t mapSize = 0;
    std::vector<uint8_t> debug;  // decompressed .gnu_debugdata
    // Two tables: the file's own symbols, and the (disjoint) MiniDebugInfo ones.
    Table<Elf64_Sym> t64, d64;
    Table<Elf32_Sym> t32, d32;
    bool ok = false;
} g;

template <typename Ehdr, typename Shdr, typename Sym>
bool Build(Table<Sym> *file, Table<Sym> *debug, const uint8_t *base, size_t size) {
    // Release ART libs export only part of their symbols via .dynsym; the rest live in the
    // xz-compressed .gnu_debugdata. LSPlant needs both, so keep both tables.
    bool haveFile = FindTable<Ehdr, Shdr, Sym>(base, size, file);
    const uint8_t *dbg = nullptr;
    size_t dbgLen = 0;
    bool haveDebug = FindDebugData<Ehdr, Shdr>(base, size, &dbg, &dbgLen) &&
                     DecompressXz(dbg, dbgLen, &g.debug) &&
                     FindTable<Ehdr, Shdr, Sym>(g.debug.data(), g.debug.size(), debug);
    return haveFile || haveDebug;
}
bool LoadTable() {
    if (g.tried) return g.ok;
    g.tried = true;
    ArtLibInfo info;
    if (!FindArtLib(&info)) {
        LOGE("libart.so not found in process");
        return false;
    }
    int fd = open(info.path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        LOGE("open %s failed", info.path);
        return false;
    }
    struct stat st{};
    unsigned char ident[EI_NIDENT] = {};
    if (fstat(fd, &st) != 0 || st.st_size < static_cast<off_t>(sizeof(ident)) ||
        read(fd, ident, sizeof(ident)) != static_cast<ssize_t>(sizeof(ident)) ||
        memcmp(ident, ELFMAG, SELFMAG) != 0) {
        close(fd);
        return false;
    }
    void *m = mmap(nullptr, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (m == MAP_FAILED) return false;
    g.map = static_cast<uint8_t *>(m);
    g.mapSize = static_cast<size_t>(st.st_size);
    g.bias = info.loadBias;
    g.is64 = ident[EI_CLASS] == ELFCLASS64;
    g.ok = g.is64 ? Build<Elf64_Ehdr, Elf64_Shdr, Elf64_Sym>(&g.t64, &g.d64, g.map, g.mapSize)
                  : Build<Elf32_Ehdr, Elf32_Shdr, Elf32_Sym>(&g.t32, &g.d32, g.map, g.mapSize);
    if (!g.ok) LOGE("no usable symbol table in %s", info.path);
    return g.ok;
}

void *Find(std::string_view key, bool prefix) {
    if (key.empty() || !LoadTable()) return nullptr;
    if (g.is64) {
        if (void *p = Lookup(g.t64, g.bias, key, prefix)) return p;
        return Lookup(g.d64, g.bias, key, prefix);
    }
    if (void *p = Lookup(g.t32, g.bias, key, prefix)) return p;
    return Lookup(g.d32, g.bias, key, prefix);
}

void *g_artHandle = nullptr;

}  // namespace

// Frees everything the resolver allocated. Safe to call repeatedly; a later query reloads.
void ReleaseArtSymbols() {
    if (g.map) munmap(g.map, g.mapSize);
    g.map = nullptr;
    g.t64 = {};
    g.d64 = {};
    g.t32 = {};
    g.d32 = {};
    std::vector<uint8_t>().swap(g.debug);
    g.tried = false;
    g.ok = false;
}

void *ResolveArtSymbol(std::string_view symbol_name) {
    if (!g_artHandle) {
        g_artHandle = dlopen("libart.so", RTLD_NOW);
        if (!g_artHandle) {
            // Fallback: find the handle of an already-loaded libart via a known symbol.
            void *any = dlsym(RTLD_DEFAULT, "_ZN3art7Runtime5CurrentEv");
            Dl_info dlinfo{};
            if (any && dladdr(any, &dlinfo) && dlinfo.dli_fname) {
                g_artHandle = dlopen(dlinfo.dli_fname, RTLD_NOW);
            }
        }
    }
    if (g_artHandle) {
        char name[512];
        if (symbol_name.size() < sizeof(name)) {
            memcpy(name, symbol_name.data(), symbol_name.size());
            name[symbol_name.size()] = '\0';
            if (void *p = dlsym(g_artHandle, name)) return p;
        }
    }
    return Find(symbol_name, false);
}

void *ResolveArtSymbolPrefix(std::string_view symbol_prefix) {
    return Find(symbol_prefix, true);
}
