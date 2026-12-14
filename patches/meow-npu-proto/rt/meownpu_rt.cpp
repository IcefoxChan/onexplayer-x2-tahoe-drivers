// meownpu_rt.cpp - C API over the HPI loader + MeowNPU 0.3.0 user client (type 1, unprivileged).
#include "rt_core.inc"
#include <fstream>
#include <iterator>
#include <IOKit/IOKitLib.h>
#include <mach/mach_time.h>
#include "meownpu_uc.h"
#include "api/vpu_jsm_job_cmd_api.h"

using namespace mrt;
static io_connect_t gConn = 0;
static uint64_t nowns() { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

class MeowBackend : public Backend {
public:
    bool alloc(uint64_t size, uint32_t type, Bo &o) override {
        uint64_t in[2] = {size, type}, out[2] = {0, 0}; uint32_t on = 2;
        kern_return_t kr = IOConnectCallScalarMethod(gConn, kMeowNPUBoAlloc, in, 2, out, &on);
        if (kr) { fprintf(stderr, "mrt: BoAlloc(%llu,%u) kr=0x%x\n", (unsigned long long)size, type, kr); return false; }
        mach_vm_address_t a = 0; mach_vm_size_t sz = 0;
        kr = IOConnectMapMemory64(gConn, (uint32_t)out[0], mach_task_self(), &a, &sz, kIOMapAnywhere | kIOMapWriteCombineCache);
        if (kr) { fprintf(stderr, "mrt: map handle %llu kr=0x%x\n", (unsigned long long)out[0], kr); return false; }
        o.cpu = (uint8_t *)a; o.vpu = out[1]; o.size = sz; o.handle = (uint32_t)out[0]; return true;
    }
    void free(Bo &b) override { b = Bo(); } // memory is released by BoFreeAll / client close
};

struct mrt_model {
    std::vector<uint8_t> blob; MeowBackend be; std::unique_ptr<BufMgr> bm; std::unique_ptr<Access> am; std::unique_ptr<elf::HostParsedInference> hpi;
    std::vector<Bo> in, out; Bo cmd; uint64_t fenceVpu = 0, batchVpu = 0; volatile uint64_t *fence = nullptr; uint64_t infId = 0;
    uint64_t runs = 0, fails = 0;
};

extern "C" {
#include "meownpu_rt.h"

int mrt_open(void) {
    if (gConn) return 0;
    io_service_t s = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("MeowNPU"));
    if (!s) return -1;
    kern_return_t kr = IOServiceOpen(s, mach_task_self(), 1, &gConn); IOObjectRelease(s);
    if (kr) { gConn = 0; fprintf(stderr, "mrt: IOServiceOpen type1 kr=0x%x\n", kr); return -2; }
    return 0;
}
void mrt_close(void) { if (gConn) { IOConnectCallScalarMethod(gConn, kMeowNPUBoFreeAll, NULL, 0, NULL, NULL); IOServiceClose(gConn); gConn = 0; } }
int mrt_state(uint32_t *bootCount) {
    MeowNPUStatus st; size_t n = sizeof st;
    if (!gConn || IOConnectCallStructMethod(gConn, kMeowNPUStatus, NULL, 0, &st, &n)) return -1;
    if (bootCount) *bootCount = st.boot_count;
    return (int)st.state;
}
int mrt_wake(void) { return gConn ? (int)IOConnectCallScalarMethod(gConn, kMeowNPUWake, NULL, 0, NULL, NULL) : -1; }
int mrt_sleepwarm(void) { return gConn ? (int)IOConnectCallScalarMethod(gConn, kMeowNPUSleepWarm, NULL, 0, NULL, NULL) : -1; }

static uint32_t tbytes(const elf::TensorRef &t) { uint64_t n = 4; for (uint32_t i = 0; i < t.dimensions_size; i++) n *= t.dimensions[i]; return (uint32_t)n; }

mrt_model *mrt_load(const char *path, uint32_t fwNnrtVer, uint64_t inferenceId) {
    if (!gConn) return nullptr;
    auto m = new mrt_model();
    try {
        std::ifstream f(path, std::ios::binary); if (!f) throw std::runtime_error("open blob");
        m->blob.assign(std::istreambuf_iterator<char>(f), {});
        m->bm.reset(new BufMgr(&m->be)); m->am.reset(new Access(m->blob.data(), m->blob.size(), m->bm.get()));
        elf::HPIConfigs cfg{}; cfg.nnVersion = elf::Version(fwNnrtVer >> 16, fwNnrtVer & 0xffff, 0); cfg.archKind = elf::platform::ArchKind::NPU5010;
        elf::DeviceDescriptor dd{}; dd.size = sizeof(dd); dd.deviceID = 0xb03e; dd.tileCount = 3;
        m->hpi.reset(new elf::HostParsedInference(m->bm.get(), m->am.get(), cfg, &dd));
        m->hpi->load();
        auto md = m->hpi->getMetadata();
        std::vector<elf::DeviceBuffer> ins, outs, prof;
        for (auto &t : md->mNetInputs) { Bo b; if (!m->be.alloc(tbytes(t), kMrtBoDma, b)) throw std::runtime_error("in alloc"); m->in.push_back(b); ins.emplace_back(b.cpu, b.vpu, tbytes(t)); }
        for (auto &t : md->mNetOutputs) { Bo b; if (!m->be.alloc(tbytes(t), kMrtBoDma, b)) throw std::runtime_error("out alloc"); m->out.push_back(b); outs.emplace_back(b.cpu, b.vpu, tbytes(t)); }
        m->hpi->applyInputOutput(ins, outs, prof);
        if (!m->be.alloc(4096, kMrtBoFw, m->cmd)) throw std::runtime_error("cmd alloc");
        // command buffer: UMD CommandHeader layout
        uint8_t *c = m->cmd.cpu; memset(c, 0, 4096);
        const uint32_t hdrOff = 128, listOff = hdrOff + sizeof(vpu_cmd_buffer_header_t) + 2 * sizeof(vpu_cmd_fence_t);
        vpu_cmd_inference_execute_t ie = {}; ie.header.type = VPU_CMD_INFERENCE_EXECUTE; ie.header.size = sizeof ie; ie.inference_id = inferenceId;
        auto pi = m->hpi->getParsedInference(); ie.host_mapped_inference.address = pi.vpu_addr(); ie.host_mapped_inference.width = (uint32_t)pi.size();
        vpu_cmd_fence_t fs = {}; fs.header.type = VPU_CMD_FENCE_SIGNAL; fs.header.size = sizeof fs; fs.offset = m->cmd.vpu + 64; fs.value = 1;
        memcpy(c + listOff, &ie, sizeof ie); memcpy(c + listOff + sizeof ie, &fs, sizeof fs);
        vpu_cmd_buffer_header_t h = {}; h.cmd_offset = listOff - hdrOff; h.cmd_buffer_size = h.cmd_offset + sizeof ie + sizeof fs;
        h.context_save_area_address = m->cmd.vpu; h.api_version = getenv("MRT_JOBAPI") ? (uint32_t)strtoul(getenv("MRT_JOBAPI"), 0, 0) : (4u << 16 | 15u);
        memcpy(c + hdrOff, &h, sizeof h);
        __sync_synchronize();
        m->fence = (volatile uint64_t *)(c + 64); m->fenceVpu = m->cmd.vpu + 64; m->batchVpu = m->cmd.vpu + hdrOff; m->infId = inferenceId;
        if (getenv("MRT_VERBOSE")) fprintf(stderr, "mrt: loaded %s: %d bos %llu bytes, pi %#llx/%zu, cmd %#llx\n", path, m->bm->count, (unsigned long long)m->bm->total, (unsigned long long)pi.vpu_addr(), pi.size(), (unsigned long long)m->cmd.vpu);
        return m;
    } catch (const std::exception &e) { fprintf(stderr, "mrt: load %s failed: %s\n", path, e.what()); delete m; return nullptr; }
}
int mrt_num_io(mrt_model *m, int out) { return out ? (int)m->out.size() : (int)m->in.size(); }
void *mrt_io(mrt_model *m, int out, int i, uint32_t *bytes) { auto &v = out ? m->out : m->in; if (i < 0 || i >= (int)v.size()) return nullptr; if (bytes) *bytes = (uint32_t)v[i].size; return v[i].cpu; }
int mrt_run(mrt_model *m, uint32_t timeoutUs, uint64_t *ns) {
    uint64_t t0 = nowns(); *m->fence = 0; __sync_synchronize();
    uint64_t in1[1] = {m->batchVpu}, job = 0; uint32_t on = 1;
    kern_return_t kr = IOConnectCallScalarMethod(gConn, kMeowNPUSubmit, in1, 1, &job, &on);
    if (kr) { m->fails++; if (ns) *ns = nowns() - t0; return -(int)(kr & 0xffff) - 1000; }
    uint64_t in2[2] = {job, timeoutUs}, o[3] = {0}; on = 3;
    kr = IOConnectCallScalarMethod(gConn, kMeowNPUJobWait, in2, 2, o, &on);
    if (ns) *ns = nowns() - t0;
    m->runs++;
    if (kr) { m->fails++; return -2; }
    if (o[0] != 0) { m->fails++; if (getenv("MRT_VERBOSE")) fprintf(stderr, "mrt: job %llu status %#llx fence %llu evtq %#llx\n", (unsigned long long)job, (unsigned long long)o[0], (unsigned long long)*m->fence, (unsigned long long)o[2]); return -3; }
    if (*m->fence != 1 && getenv("MRT_VERBOSE")) fprintf(stderr, "mrt: job %llu done but fence %llu\n", (unsigned long long)job, (unsigned long long)*m->fence);
    return 0;
}
void mrt_unload(mrt_model *m) { delete m; }

void mrt_debug_dump(void) {
    MeowNPUDebug d; size_t n = sizeof d;
    kern_return_t kr = gConn ? IOConnectCallStructMethod(gConn, kMeowNPUDebug, NULL, 0, &d, &n) : -1;
    if (kr) { fprintf(stderr, "mrt: debug kr=0x%x\n", kr); return; }
    fprintf(stderr, "mrt dbg: ipc rc %d type 0x%x resp 0x%x result 0x%x | db %u jobq %#llx h %u t %u | done id %u st %#x n %u/%u | msgs %u irq %u ubo %u evtq p %#x c %#x\n",
        d.last_ipc_rc, d.last_ipc_type, d.last_resp_type, d.last_resp_result, d.db_reg, (unsigned long long)d.jobq_vpu, d.jobq_head, d.jobq_tail, d.done_id, d.done_status, d.jobs_done, d.jobs_submitted, d.msg_count, d.irq_count, d.ubo_count, d.evtq_prod, d.evtq_cons);
    for (unsigned i = 0; i < 8 && i < d.msg_count; i++) { MeowNPUMsgLog *l = &d.msgs[i]; fprintf(stderr, "  msg ch %u type 0x%x st %u req %u res 0x%x w %08x %08x %08x %08x %08x %08x\n", l->chan, l->type, l->status, l->request_id, l->result, l->w[0], l->w[1], l->w[2], l->w[3], l->w[4], l->w[5]); }
    for (int i = 0; i < 4; i++) if (d.evt[i][0]) fprintf(stderr, "  evt %d: %08x %08x %08x %08x %08x %08x %08x %08x\n", i, d.evt[i][0], d.evt[i][1], d.evt[i][2], d.evt[i][3], d.evt[i][4], d.evt[i][5], d.evt[i][6], d.evt[i][7]);
}

const char *mrt_io_name(mrt_model *m, int out, int i) {
    auto md = m->hpi->getMetadata(); auto &v = out ? md->mNetOutputs : md->mNetInputs;
    if (i < 0 || i >= (int)v.size()) return nullptr; return (const char *)&v[i].name;
}
}
