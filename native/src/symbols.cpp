// Symbol resolver for libart.so (.dynsym via dlsym + .symtab/.dynsym via ELF file parsing).
// Required by LSPlant InitInfo::art_symbol_resolver / art_symbol_prefix_resolver.
#include <dlfcn.h>
#include <elf.h>
#include <fcntl.h>
#include <link.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <android/log.h>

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

#define XZ_USE_CRC64
extern "C" {
#include "xz.h"
}

// Collects symbols from a (possibly decompressed) ELF image held in memory.
// Prefers the full .symtab; falls back to .dynsym. Returns -1 on a malformed
// image, 0 when no usable symbol table exists, 1 on success.
template <typename Ehdr, typename Shdr, typename Sym>
int CollectSymbols(const uint8_t *map, size_t size, uintptr_t loadBias,
                   std::unordered_map<std::string, void *> *exact,
                   std::vector<std::pair<std::string, void *>> *all) {
    if (size < sizeof(Ehdr)) return -1;
    auto *ehdr = reinterpret_cast<const Ehdr *>(map);
    if (memcmp(ehdr->e_ident, ELFMAG, SELFMAG) != 0) return -1;
    if (ehdr->e_shoff == 0 || ehdr->e_shentsize != sizeof(Shdr)) return 0;
    if (ehdr->e_shoff + static_cast<size_t>(ehdr->e_shnum) * sizeof(Shdr) > size) return -1;
    auto *shdrs = reinterpret_cast<const Shdr *>(map + ehdr->e_shoff);
    const char *strtab = nullptr;
    const Sym *syms = nullptr;
    size_t count = 0;
    for (int pass = 0; pass < 2 && !syms; pass++) {
        uint32_t want = pass == 0 ? SHT_SYMTAB : SHT_DYNSYM;
        for (int i = 0; i < ehdr->e_shnum; i++) {
            if (shdrs[i].sh_type != want) continue;
            if (shdrs[i].sh_link >= ehdr->e_shnum) continue;
            if (shdrs[i].sh_offset + shdrs[i].sh_size > size) continue;
            syms = reinterpret_cast<const Sym *>(map + shdrs[i].sh_offset);
            count = shdrs[i].sh_size / sizeof(Sym);
            strtab = reinterpret_cast<const char *>(map + shdrs[shdrs[i].sh_link].sh_offset);
            break;
        }
    }
    if (!syms || !strtab) return 0;
    for (size_t i = 0; i < count; i++) {
        const Sym &sym = syms[i];
        if (sym.st_shndx == SHN_UNDEF || sym.st_value == 0) continue;
        const char *name = strtab + sym.st_name;
        if (!*name) continue;
        void *addr = reinterpret_cast<void *>(loadBias + static_cast<uintptr_t>(sym.st_value));
        all->emplace_back(name, addr);
        exact->emplace(name, addr);
    }
    return 1;
}

// Decompresses the xz stream stored in .gnu_debugdata (MiniDebugInfo).
bool DecompressXz(const uint8_t *in, size_t inSize, std::vector<uint8_t> *out) {
    xz_crc32_init();
    xz_crc64_init();
    struct xz_dec *dec = xz_dec_init(XZ_DYNALLOC, 1u << 26);
    if (!dec) return false;
    out->clear();
    out->resize(inSize * 8 + (1u << 20));
    struct xz_buf buf{};
    buf.in = in;
    buf.in_pos = 0;
    buf.in_size = inSize;
    buf.out = out->data();
    buf.out_pos = 0;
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

template <typename Ehdr, typename Shdr, typename Sym>
bool ParseElfFile(const char *path, uintptr_t loadBias,
                  std::unordered_map<std::string, void *> *exact,
                  std::vector<std::pair<std::string, void *>> *all) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        LOGE("open %s failed", path);
        return false;
    }
    struct stat st{};
    if (fstat(fd, &st) != 0 || st.st_size < static_cast<off_t>(sizeof(Ehdr))) {
        close(fd);
        return false;
    }
    auto *map = static_cast<const uint8_t *>(
            mmap(nullptr, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0));
    close(fd);
    if (map == MAP_FAILED) return false;

    bool ok = false;
    do {
        auto *ehdr = reinterpret_cast<const Ehdr *>(map);
        if (memcmp(ehdr->e_ident, ELFMAG, SELFMAG) != 0) break;
        size_t size = static_cast<size_t>(st.st_size);

        // 1) real .symtab / .dynsym in the file itself
        int r = CollectSymbols<Ehdr, Shdr, Sym>(map, size, loadBias, exact, all);
        // Release ART libs only carry .dynsym; the internal symbols LSPlant needs
        // live in the xz-compressed .gnu_debugdata section.
        bool haveFullSymtab = false;
        if (ehdr->e_shoff != 0 && ehdr->e_shentsize == sizeof(Shdr) &&
            ehdr->e_shoff + static_cast<size_t>(ehdr->e_shnum) * sizeof(Shdr) <= size) {
            auto *shdrs = reinterpret_cast<const Shdr *>(map + ehdr->e_shoff);
            for (int i = 0; i < ehdr->e_shnum; i++) {
                if (shdrs[i].sh_type == SHT_SYMTAB) haveFullSymtab = true;
            }
            if (!haveFullSymtab && ehdr->e_shstrndx < ehdr->e_shnum) {
                const char *shstr = reinterpret_cast<const char *>(
                        map + shdrs[ehdr->e_shstrndx].sh_offset);
                for (int i = 0; i < ehdr->e_shnum; i++) {
                    if (strcmp(shstr + shdrs[i].sh_name, ".gnu_debugdata") != 0) continue;
                    if (shdrs[i].sh_offset + shdrs[i].sh_size > size) break;
                    std::vector<uint8_t> dbg;
                    if (DecompressXz(map + shdrs[i].sh_offset,
                                     static_cast<size_t>(shdrs[i].sh_size), &dbg)) {
                        int r2 = CollectSymbols<Ehdr, Shdr, Sym>(dbg.data(), dbg.size(),
                                                                 loadBias, exact, all);
                        if (r2 > 0) r = 1;
                    }
                    break;
                }
            }
        }
        ok = r > 0;
    } while (false);

    munmap(const_cast<uint8_t *>(map), st.st_size);
    return ok;
}
std::unordered_map<std::string, void *> g_exact;
std::vector<std::pair<std::string, void *>> g_all;
bool g_loaded = false;
void *g_artHandle = nullptr;

void LoadSymbols() {
    if (g_loaded) return;
    g_loaded = true;
    ArtLibInfo info;
    if (!FindArtLib(&info)) {
        LOGE("libart.so not found in process");
        return;
    }
    int fd = open(info.path, O_RDONLY | O_CLOEXEC);
    unsigned char cls = ELFCLASSNONE;
    if (fd >= 0) {
        unsigned char ident[EI_NIDENT] = {};
        if (read(fd, ident, sizeof(ident)) == static_cast<ssize_t>(sizeof(ident)) &&
            memcmp(ident, ELFMAG, SELFMAG) == 0) {
            cls = ident[EI_CLASS];
        }
        close(fd);
    }
    bool ok;
    if (cls == ELFCLASS64) {
        ok = ParseElfFile<Elf64_Ehdr, Elf64_Shdr, Elf64_Sym>(info.path, info.loadBias, &g_exact,
                                                              &g_all);
    } else if (cls == ELFCLASS32) {
        ok = ParseElfFile<Elf32_Ehdr, Elf32_Shdr, Elf32_Sym>(info.path, info.loadBias, &g_exact,
                                                             &g_all);
    } else {
        ok = false;
    }
    if (!ok) LOGE("failed to parse ELF symtab of %s", info.path);
}

}  // namespace

void *ResolveArtSymbol(std::string_view symbol_name) {
    if (!g_artHandle) {
        g_artHandle = dlopen("libart.so", RTLD_NOW);
        if (!g_artHandle) {
            // Fallback: find the handle of an already-loaded libart via a known symbol.
            void *any = dlsym(RTLD_DEFAULT, "_ZN3art7Runtime5CurrentEv");
            if (any) {
                Dl_info dlinfo{};
                if (dladdr(any, &dlinfo) && dlinfo.dli_fname) {
                    g_artHandle = dlopen(dlinfo.dli_fname, RTLD_NOW);
                }
            }
        }
    }
    if (g_artHandle) {
        std::string name(symbol_name);
        if (void *p = dlsym(g_artHandle, name.c_str())) return p;
    }
    LoadSymbols();
    auto it = g_exact.find(std::string(symbol_name));
    return it != g_exact.end() ? it->second : nullptr;
}

void *ResolveArtSymbolPrefix(std::string_view symbol_prefix) {
    LoadSymbols();
    for (auto &[name, addr] : g_all) {
        if (name.size() >= symbol_prefix.size() &&
            name.compare(0, symbol_prefix.size(), symbol_prefix) == 0) {
            return addr;
        }
    }
    return nullptr;
}
