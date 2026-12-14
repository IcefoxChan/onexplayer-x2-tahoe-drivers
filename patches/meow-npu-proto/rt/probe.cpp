#include "rt_core.inc"
#include <fstream>
#include <iterator>
#include <bitset>
using namespace mrt;
static void pt(const char *k, const elf::TensorRef &t) {
    printf("  %s '%s' dtype %d dims[", k, (const char *)&t.name, (int)t.data_type);
    for (uint32_t i = 0; i < t.dimensions_size; i++) printf("%u%s", t.dimensions[i], i + 1 < t.dimensions_size ? "," : "");
    printf("] strides[");
    for (uint32_t i = 0; i < t.strides_size; i++) printf("%llu%s", (unsigned long long)t.strides[i], i + 1 < t.strides_size ? "," : "");
    printf("] order %#llx\n", (unsigned long long)t.order);
}
int main(int argc, char **argv) {
    std::ifstream f(argv[1], std::ios::binary); std::vector<uint8_t> blob((std::istreambuf_iterator<char>(f)), {});
    FakeBackend be; BufMgr bm(&be); Access am(blob.data(), blob.size(), &bm);
    elf::HPIConfigs cfg{}; cfg.nnVersion = elf::Version(11, 13, 0); cfg.archKind = elf::platform::ArchKind::NPU5010;
    elf::DeviceDescriptor dd{}; dd.size = sizeof(dd); dd.deviceID = 0xb03e; dd.revision = 0; dd.tileCount = argc > 2 ? atoi(argv[2]) : 3;
    try {
        elf::HostParsedInference hpi(&bm, &am, cfg, &dd);
        auto cs = hpi.readCompatibilityString(); printf("compat: %s\n", cs ? cs->c_str() : "(none)");
        hpi.load();
        auto md = hpi.getMetadata();
        printf("blob %zu bytes; MI %s ELF %s\n", blob.size(), hpi.getMIVersion().toString().c_str(), hpi.getElfABIVersion().toString().c_str());
        for (auto &t : md->mNetInputs) pt("netIn", t);
        for (auto &t : md->mNetOutputs) pt("netOut", t);
        for (auto &t : md->mInTensorDescriptors) pt("inDesc", t);
        for (auto &t : md->mOutTensorDescriptors) pt("outDesc", t);
        auto pi = hpi.getParsedInference();
        printf("parsedInference vpu %#llx size %zu; HPI size %zu\n", (unsigned long long)pi.vpu_addr(), pi.size(), hpi.getHPISize());
        printf("buffers: %d live, total %llu bytes, sharable %d, zero %d, inputs %zu outputs %zu\n", bm.count, (unsigned long long)bm.total, bm.sharable, bm.zero, hpi.getInputBuffers().size(), hpi.getOutputBuffers().size());
    } catch (const std::exception &e) { printf("EXC %s\n", e.what()); return 1; }
}

