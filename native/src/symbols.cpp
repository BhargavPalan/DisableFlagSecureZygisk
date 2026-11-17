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

template <typename Ehdr, typename Shdr, typename Sym>
bool ParseElfFile(const char *path, uintptr_t loadBias,
                  std::unordered_map<std::string, void *> *exact,
                  std::vector<std::pair<std::string, void *>> *all) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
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
        if (ehdr->e_shoff == 0 || ehdr->e_shentsize != sizeof(Shdr)) break;
        auto *shdrs = reinterpret_cast<const Shdr *>(map + ehdr->e_shoff);
        const char *strtab = nullptr;
        const Sym *syms = nullptr;
        size_t count = 0;
        // Prefer the full .symtab; fall back to .dynsym.
        for (int i = 0; i < ehdr->e_shnum; i++) {
            if (shdrs[i].sh_type != SHT_SYMTAB) continue;
            syms = reinterpret_cast<const Sym *>(map + shdrs[i].sh_offset);
            count = shdrs[i].sh_size / sizeof(Sym);
            strtab = reinterpret_cast<const char *>(map + shdrs[shdrs[i].sh_link].sh_offset);
            break;
        }
        if (!syms) {
            for (int i = 0; i < ehdr->e_shnum; i++) {
                if (shdrs[i].sh_type != SHT_DYNSYM) continue;
                syms = reinterpret_cast<const Sym *>(map + shdrs[i].sh_offset);
                count = shdrs[i].sh_size / sizeof(Sym);
                strtab =
                        reinterpret_cast<const char *>(map + shdrs[shdrs[i].sh_link].sh_offset);
                break;
            }
        }
        if (!syms || !strtab) break;
        for (size_t i = 0; i < count; i++) {
            const Sym &sym = syms[i];
            if (sym.st_shndx == SHN_UNDEF || sym.st_value == 0) continue;
            const char *name = strtab + sym.st_name;
            if (!*name) continue;
            void *addr = reinterpret_cast<void *>(loadBias + static_cast<uintptr_t>(sym.st_value));
            all->emplace_back(name, addr);
            exact->emplace(name, addr);
        }
        ok = true;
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
        read(fd, &cls, 1);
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
