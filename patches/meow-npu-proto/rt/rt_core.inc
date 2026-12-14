// meownpu-rt: minimal NPU5010 inference runtime (ELF/HPI loader + job submission) for MeowNPU on macOS.
// Backend: FakeBackend (malloc, for parse tests on any host) or MeowBackend (IOKit MeowNPU user client).
#include <vpux_hpi.hpp>
#include <vpux_headers/metadata.hpp>
#include <vpux_elf/accessor.hpp>
#include <vpux_elf/types/vpu_extensions.hpp>
#include <vpux_elf/types/data_types.hpp>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <map>
#include <memory>
#include <string>
#include <stdexcept>
#include "meownpu_rt.h"

namespace mrt {

struct Bo { uint8_t *cpu = nullptr; uint64_t vpu = 0; uint64_t size = 0; uint32_t handle = 0; };

class Backend {
public:
    virtual ~Backend() = default;
    virtual bool alloc(uint64_t size, uint32_t type, Bo &out) = 0; // type: kMrtBoFw/Shave/Dma
    virtual void free(Bo &b) = 0;
};

class FakeBackend : public Backend {
    uint64_t next[3] = {0x100000000ull, 0x80000000ull, 0x200000000ull};
public:
    bool alloc(uint64_t size, uint32_t type, Bo &o) override {
        uint64_t s = (size + 0xfff) & ~0xfffull; if (!s) s = 0x1000;
        void *p = nullptr; if (posix_memalign(&p, 4096, s)) return false; memset(p, 0, s);
        o.cpu = (uint8_t *)p; o.size = s; o.vpu = next[type]; next[type] += (s + 0xffff) & ~0xffffull; return true;
    }
    void free(Bo &b) override { ::free(b.cpu); b = Bo(); }
};

class BufMgr : public elf::BufferManager {
public:
    Backend *be; std::map<uint8_t *, Bo> bos; uint64_t total = 0; int count = 0, sharable = 0, zero = 0; std::vector<Bo> zeroBos;
    explicit BufMgr(Backend *b) : be(b) {}
    ~BufMgr() override { for (auto &kv : bos) be->free(kv.second); for (auto &z : zeroBos) be->free(z); }
    static uint32_t typeOf(elf::Elf_Xword f) {
        if (f & elf::SHF_EXECINSTR) return kMrtBoFw;
        if (f & elf::VPU_SHF_PROC_SHAVE) return kMrtBoShave;
        return kMrtBoDma;
    }
    elf::DeviceBuffer allocate(const elf::BufferSpecs &s) override {
        Bo b; uint32_t t = typeOf(s.procFlags);
        if (s.isSharable()) sharable++;
        if (s.size == 0) { if (!be->alloc(1, t, b)) throw elf::AllocError("alloc0"); zeroBos.push_back(b); zero++; return elf::DeviceBuffer(nullptr, b.vpu, 0); }
        uint64_t al = s.alignment ? s.alignment : 1;
        if (!be->alloc(s.size + (al > 4096 ? al : 0), t, b)) throw elf::AllocError("alloc");
        uint64_t off = 0; if (al > 4096 && (b.vpu % al)) off = al - (b.vpu % al);
        bos[b.cpu] = b; total += b.size; count++;
        if (getenv("MRT_VERBOSE")) fprintf(stderr, "alloc size %#llx align %#llx flags %#llx -> type %u vpu %#llx%s\n", (unsigned long long)s.size, (unsigned long long)s.alignment, (unsigned long long)s.procFlags, t, (unsigned long long)(b.vpu + off), s.isSharable() ? " sharable" : "");
        return elf::DeviceBuffer(b.cpu + off, b.vpu + off, s.size);
    }
    void deallocate(elf::DeviceBuffer &d) override {
        if (!d.cpu_addr()) return;
        for (auto it = bos.begin(); it != bos.end(); ++it)
            if (d.cpu_addr() >= it->first && d.cpu_addr() < it->first + it->second.size) { total -= it->second.size; count--; be->free(it->second); bos.erase(it); return; }
    }
    void lock(elf::DeviceBuffer &) override {}
    void unlock(elf::DeviceBuffer &) override {}
    size_t copy(elf::DeviceBuffer &to, const uint8_t *from, size_t n) override { memcpy(to.cpu_addr(), from, n); return n; }
};

class Access : public elf::AccessManager {
    const uint8_t *blob; BufMgr *bm;
public:
    Access(const uint8_t *b, size_t n, BufMgr *m) : AccessManager(n), blob(b), bm(m) {}
    std::unique_ptr<elf::ManagedBuffer> readInternal(size_t off, const elf::BufferSpecs &s) override {
        if (s.size > getSize() || off > getSize() - s.size) throw elf::AccessError("oob");
        if (s.procFlags & (elf::SHF_EXECINSTR | elf::VPU_SHF_PROC_DMA | elf::VPU_SHF_PROC_SHAVE | elf::SHF_ALLOC)) {
            auto b = std::make_unique<elf::AllocatedDeviceBuffer>(bm, s);
            elf::DeviceBuffer d = b->getBuffer(); memcpy(d.cpu_addr(), blob + off, d.size()); return b;
        }
        auto b = std::make_unique<elf::DynamicBuffer>(s);
        elf::DeviceBuffer d = b->getBuffer(); memcpy(d.cpu_addr(), blob + off, d.size()); return b;
    }
    void readExternal(size_t off, elf::ManagedBuffer &buf) override {
        elf::DeviceBuffer d = buf.getBuffer(); memcpy(d.cpu_addr(), blob + off, d.size());
    }
};

} // namespace mrt

