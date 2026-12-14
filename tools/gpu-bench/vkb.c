// vkb.c: raw Vulkan micro-benchmarks straight on Mesa ANV (no NVMTL): FP32 FMA peak, buffer bandwidth, fill rate.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include <time.h>
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan_core.h>
#include "spv.h"
#define CK(x) do { VkResult _r = (x); if (_r) { printf("FAIL %s = %d (line %d)\n", #x, _r, __LINE__); exit(1); } } while (0)
static PFN_vkGetInstanceProcAddr gipa; static VkInstance inst; static VkPhysicalDevice pd; static VkDevice dev; static VkQueue q;
static uint32_t qf; static float tsPeriod; static VkPhysicalDeviceMemoryProperties mp;
#define F(n) static PFN_##n n;
#define FNS X(vkCreateDevice) X(vkGetDeviceQueue) X(vkCreateBuffer) X(vkGetBufferMemoryRequirements) X(vkAllocateMemory) X(vkBindBufferMemory) \
 X(vkCreateShaderModule) X(vkCreateDescriptorSetLayout) X(vkCreatePipelineLayout) X(vkCreateComputePipelines) X(vkCreateDescriptorPool) \
 X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets) X(vkCreateCommandPool) X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer) \
 X(vkEndCommandBuffer) X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets) X(vkCmdPushConstants) X(vkCmdDispatch) X(vkQueueSubmit) \
 X(vkQueueWaitIdle) X(vkCreateQueryPool) X(vkCmdResetQueryPool) X(vkCmdWriteTimestamp) X(vkGetQueryPoolResults) X(vkCmdCopyBuffer) \
 X(vkCreateImage) X(vkGetImageMemoryRequirements) X(vkBindImageMemory) X(vkCreateImageView) X(vkCreateRenderPass) X(vkCreateFramebuffer) \
 X(vkCreateGraphicsPipelines) X(vkCmdBeginRenderPass) X(vkCmdEndRenderPass) X(vkCmdDraw) X(vkResetCommandBuffer) X(vkCmdPipelineBarrier) X(vkCmdFillBuffer)
#define X(n) F(n)
FNS
#undef X
static PFN_vkGetDeviceProcAddr gdpa;
static uint32_t memtype(uint32_t bits, VkMemoryPropertyFlags want) {
  for (uint32_t i = 0; i < mp.memoryTypeCount; i++) if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return i;
  return 0; }
static VkBuffer mkbuf(VkDeviceSize sz, VkMemoryPropertyFlags want) {
  VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, 0, 0, sz, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT };
  VkBuffer b; CK(vkCreateBuffer(dev, &bi, 0, &b)); VkMemoryRequirements r; vkGetBufferMemoryRequirements(dev, b, &r);
  VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, 0, r.size, memtype(r.memoryTypeBits, want) };
  VkDeviceMemory m; CK(vkAllocateMemory(dev, &ai, 0, &m)); CK(vkBindBufferMemory(dev, b, m, 0)); return b; }
static VkShaderModule mod(const unsigned char *c, unsigned n) { VkShaderModuleCreateInfo si = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, 0, 0, n, (const uint32_t *)c };
  VkShaderModule m; CK(vkCreateShaderModule(dev, &si, 0, &m)); return m; }
static VkCommandPool pool; static VkCommandBuffer cb; static VkQueryPool qp;
static void begin(void) { vkResetCommandBuffer(cb, 0); VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, 0, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
  CK(vkBeginCommandBuffer(cb, &bi)); vkCmdResetQueryPool(cb, qp, 0, 2); vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, qp, 0); }
static double endsec(void) { vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, 1); CK(vkEndCommandBuffer(cb));
  VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO, 0, 0, 0, 0, 1, &cb }; CK(vkQueueSubmit(q, 1, &si, 0)); CK(vkQueueWaitIdle(q));
  uint64_t t[2]; CK(vkGetQueryPoolResults(dev, qp, 0, 2, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT)); return (t[1] - t[0]) * tsPeriod * 1e-9; }
struct CP { VkPipeline p; VkPipelineLayout l; VkDescriptorSet s; };
static struct CP compute(const unsigned char *c, unsigned n, VkBuffer b0, VkBuffer b1) {
  static VkDescriptorPool dp; if (!dp) { VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 16 };
    VkDescriptorPoolCreateInfo di = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, 0, 0, 8, 1, &ps }; CK(vkCreateDescriptorPool(dev, &di, 0, &dp)); }
  VkDescriptorSetLayoutBinding lb[2] = { { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT }, { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT } };
  VkDescriptorSetLayoutCreateInfo li = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, 0, 0, 2, lb }; VkDescriptorSetLayout dl; CK(vkCreateDescriptorSetLayout(dev, &li, 0, &dl));
  VkPushConstantRange pr = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 8 };
  VkPipelineLayoutCreateInfo pli = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, 0, 0, 1, &dl, 1, &pr }; struct CP r; CK(vkCreatePipelineLayout(dev, &pli, 0, &r.l));
  VkComputePipelineCreateInfo ci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, 0, 0, { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_COMPUTE_BIT, mod(c, n), "main" }, r.l };
  CK(vkCreateComputePipelines(dev, 0, 1, &ci, 0, &r.p));
  VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, 0, dp, 1, &dl }; CK(vkAllocateDescriptorSets(dev, &ai, &r.s));
  VkDescriptorBufferInfo bi[2] = { { b0, 0, VK_WHOLE_SIZE }, { b1 ? b1 : b0, 0, VK_WHOLE_SIZE } };
  VkWriteDescriptorSet w[2] = { { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, 0, r.s, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 0, &bi[0] }, { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, 0, r.s, 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 0, &bi[1] } };
  vkUpdateDescriptorSets(dev, 2, w, 0, 0); return r; }
static void bindc(struct CP *c, uint32_t a, float k) { struct { uint32_t a; float k; } pc = { a, k };
  vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, c->p); vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, c->l, 0, 1, &c->s, 0, 0);
  vkCmdPushConstants(cb, c->l, VK_SHADER_STAGE_COMPUTE_BIT, 0, 8, &pc); }
int main(int argc, char **argv) {
  const char *lib = argc > 1 ? argv[1] : "/Library/GPUBundles/nvmtl/libvulkan_intel.dylib";
  void *h = dlopen(lib, RTLD_NOW | RTLD_LOCAL); if (!h) { printf("dlopen: %s\n", dlerror()); return 1; }
  gipa = (PFN_vkGetInstanceProcAddr)dlsym(h, "vk_icdGetInstanceProcAddr"); if (!gipa) gipa = (PFN_vkGetInstanceProcAddr)dlsym(h, "vkGetInstanceProcAddr");
  VkApplicationInfo ai = { VK_STRUCTURE_TYPE_APPLICATION_INFO, 0, "vkb", 1, "vkb", 1, VK_API_VERSION_1_1 };
  VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, 0, 0, &ai };
  CK(((PFN_vkCreateInstance)gipa(0, "vkCreateInstance"))(&ici, 0, &inst));
  uint32_t n = 1; CK(((PFN_vkEnumeratePhysicalDevices)gipa(inst, "vkEnumeratePhysicalDevices"))(inst, &n, &pd));
  VkPhysicalDeviceProperties pp; ((PFN_vkGetPhysicalDeviceProperties)gipa(inst, "vkGetPhysicalDeviceProperties"))(pd, &pp); tsPeriod = pp.limits.timestampPeriod;
  ((PFN_vkGetPhysicalDeviceMemoryProperties)gipa(inst, "vkGetPhysicalDeviceMemoryProperties"))(pd, &mp);
  printf("device: %s (driver 0x%x, api %u.%u) tsPeriod %.2f ns\n", pp.deviceName, pp.driverVersion, VK_VERSION_MAJOR(pp.apiVersion), VK_VERSION_MINOR(pp.apiVersion), tsPeriod);
  for (uint32_t i = 0; i < mp.memoryTypeCount; i++) printf("  memtype %u heap %u flags 0x%x%s%s%s%s\n", i, mp.memoryTypes[i].heapIndex, mp.memoryTypes[i].propertyFlags,
     mp.memoryTypes[i].propertyFlags & 1 ? " DEVICE_LOCAL" : "", mp.memoryTypes[i].propertyFlags & 2 ? " HOST_VISIBLE" : "", mp.memoryTypes[i].propertyFlags & 4 ? " COHERENT" : "", mp.memoryTypes[i].propertyFlags & 8 ? " CACHED" : "");
  for (uint32_t i = 0; i < mp.memoryHeapCount; i++) printf("  heap %u %.0f MB flags 0x%x\n", i, mp.memoryHeaps[i].size / 1048576.0, mp.memoryHeaps[i].flags);
  float pr = 1; VkDeviceQueueCreateInfo qi = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, 0, 0, 0, 1, &pr };
  const char *dext[] = { "VK_EXT_external_memory_host" }; VkDeviceCreateInfo dci = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, 0, 0, 1, &qi, 0, 0, 1, dext };
  CK(((PFN_vkCreateDevice)gipa(inst, "vkCreateDevice"))(pd, &dci, 0, &dev));
  gdpa = (PFN_vkGetDeviceProcAddr)gipa(inst, "vkGetDeviceProcAddr");
#define X(n) n = (PFN_##n)gdpa(dev, #n); if (!n) n = (PFN_##n)gipa(inst, #n); if (!n) { printf("no %s\n", #n); return 1; }
  FNS
#undef X
  vkGetDeviceQueue(dev, 0, 0, &q);
  VkCommandPoolCreateInfo pci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, 0, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, 0 }; CK(vkCreateCommandPool(dev, &pci, 0, &pool));
  VkCommandBufferAllocateInfo cai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, 0, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 }; CK(vkAllocateCommandBuffers(dev, &cai, &cb));
  VkQueryPoolCreateInfo qpi = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, 0, 0, VK_QUERY_TYPE_TIMESTAMP, 2 }; CK(vkCreateQueryPool(dev, &qpi, 0, &qp));
  double best = 1e9; int fillonly = getenv("VKB_FILLONLY") != 0;
  if (!fillonly) {
  // FP32
  VkBuffer ob = mkbuf(1 << 20, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  struct CP fma = compute(fma_comp_spv, fma_comp_spv_len, ob, 0);
  const uint32_t groups = 4096, iters = 2048; best = 1e9;
  int reps = getenv("VKB_REPS") ? atoi(getenv("VKB_REPS")) : 6; double flops1 = (double)groups * 256 * iters * 8 * 4 * 2;
  for (int r = 0; r < reps; r++) { begin(); bindc(&fma, iters, 0.9999f); vkCmdDispatch(cb, groups, 1, 1); double s = endsec(); if (s < best) best = s; if (reps > 6 && r % (reps / 8) == 0) printf("  fma run %d: %.3f TFLOPS\n", r, flops1 / s / 1e12); }
  double flops = (double)groups * 256 * iters * 8 * 4 * 2;
  printf("FP32 FMA: %.3f TFLOPS (%.2f ms for %.1f GFLOP)\n", flops / best / 1e12, best * 1e3, flops / 1e9);
  // bandwidth
  const VkDeviceSize SZ = 256ull << 20; VkBuffer A = mkbuf(SZ, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT), B = mkbuf(SZ, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  begin(); vkCmdFillBuffer(cb, A, 0, SZ, 0x3f800000u); vkCmdFillBuffer(cb, B, 0, SZ, 0); endsec();
  struct CP cp = compute(copy_comp_spv, copy_comp_spv_len, A, B), rd = compute(read_comp_spv, read_comp_spv_len, A, B);
  best = 1e9; for (int r = 0; r < 5; r++) { begin(); bindc(&cp, 0, 0); vkCmdDispatch(cb, (uint32_t)(SZ / 16 / 256), 1, 1); double s = endsec(); if (s < best) best = s; }
  printf("shader copy 256 MB: %.1f GB/s (read+write)\n", 2.0 * SZ / best / 1e9);
  best = 1e9; for (int r = 0; r < 5; r++) { begin(); bindc(&rd, (uint32_t)(SZ / 16), -1.f); vkCmdDispatch(cb, 2048, 1, 1); double s = endsec(); if (s < best) best = s; }
  printf("shader read 256 MB: %.1f GB/s\n", 1.0 * SZ / best / 1e9);
  best = 1e9; for (int r = 0; r < 5; r++) { begin(); VkBufferCopy bc = { 0, 0, SZ }; vkCmdCopyBuffer(cb, A, B, 1, &bc); double s = endsec(); if (s < best) best = s; }
  printf("vkCmdCopyBuffer 256 MB: %.1f GB/s (read+write)\n", 2.0 * SZ / best / 1e9);
  best = 1e9; for (int r = 0; r < 5; r++) { begin(); vkCmdFillBuffer(cb, B, 0, SZ, 7); double s = endsec(); if (s < best) best = s; }
  printf("vkCmdFillBuffer 256 MB: %.1f GB/s (write)\n", 1.0 * SZ / best / 1e9);
  // L2-resident bandwidth (4 MB)
  { const VkDeviceSize s4 = 4ull << 20; best = 1e9; for (int r = 0; r < 5; r++) { begin(); for (int k = 0; k < 64; k++) { bindc(&rd, (uint32_t)(s4 / 16), -1.f); vkCmdDispatch(cb, 256, 1, 1); } double s = endsec(); if (s < best) best = s; }
    printf("shader read 4 MB x64 (cache-resident): %.1f GB/s\n", 64.0 * s4 / best / 1e9); }
  { VkBuffer tb1 = mkbuf(4096, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT); double tot = 0, mx = 0; int N = 300; struct timespec a, b;
    for (int r = 0; r < N; r++) { vkResetCommandBuffer(cb, 0); VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, 0, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
      CK(vkBeginCommandBuffer(cb, &bi)); vkCmdFillBuffer(cb, tb1, 0, 4096, r); CK(vkEndCommandBuffer(cb)); VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO, 0, 0, 0, 0, 1, &cb };
      clock_gettime(CLOCK_MONOTONIC, &a); CK(vkQueueSubmit(q, 1, &si, 0)); CK(vkQueueWaitIdle(q)); clock_gettime(CLOCK_MONOTONIC, &b);
      double w = (b.tv_sec - a.tv_sec) + (b.tv_nsec - a.tv_nsec) * 1e-9; tot += w; if (w > mx) mx = w; }
    printf("Vulkan tiny submit->idle: avg %.3f ms max %.3f ms\n", tot / N * 1e3, mx * 1e3); }
  }
  // fill rate
  const uint32_t W = getenv("VKB_FILL") ? atoi(getenv("VKB_FILL")) : 4096, H = W;
  int mode = getenv("VKB_MODE") ? atoi(getenv("VKB_MODE")) : 0;
  static const char *mname[] = { "OPTIMAL devmem", "LINEAR devmem(t0)", "LINEAR host-visible coherent(t1)", "LINEAR host cached(t2)", "LINEAR host-pointer import" };
  VkImageCreateInfo ii = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, 0, 0, VK_IMAGE_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, { W, H, 1 }, 1, 1, VK_SAMPLE_COUNT_1_BIT, mode ? VK_IMAGE_TILING_LINEAR : VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 0, 0, 0, mode ? VK_IMAGE_LAYOUT_PREINITIALIZED : VK_IMAGE_LAYOUT_UNDEFINED };
  VkImage img; CK(vkCreateImage(dev, &ii, 0, &img)); VkMemoryRequirements mr; vkGetImageMemoryRequirements(dev, img, &mr);
  VkDeviceMemory im; VkMemoryPropertyFlags want[] = { 1, 1, 7, 15 };
  if (mode < 4) { uint32_t t = mode == 1 ? 0 : memtype(mr.memoryTypeBits, want[mode]);
    VkMemoryAllocateInfo mai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, 0, mr.size, t }; CK(vkAllocateMemory(dev, &mai, 0, &im)); printf("fill target: %s, memtype %u, size %llu\n", mname[mode], t, (unsigned long long)mr.size); }
  else { PFN_vkGetMemoryHostPointerPropertiesEXT ghp = (PFN_vkGetMemoryHostPointerPropertiesEXT)gdpa(dev, "vkGetMemoryHostPointerPropertiesEXT");
    size_t sz = (mr.size + 65535) & ~(size_t)65535; void *p = 0; posix_memalign(&p, 65536, sz); memset(p, 0, sz);
    VkMemoryHostPointerPropertiesEXT mhp = { VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT }; CK(ghp(dev, VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT, p, &mhp));
    uint32_t t = memtype(mr.memoryTypeBits & mhp.memoryTypeBits, 7);
    VkImportMemoryHostPointerInfoEXT imp = { VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT, 0, VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT, p };
    VkMemoryAllocateInfo mai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &imp, sz, t }; CK(vkAllocateMemory(dev, &mai, 0, &im));
    printf("fill target: %s, importable types 0x%x, memtype %u\n", mname[mode], mhp.memoryTypeBits, t); }
  CK(vkBindImageMemory(dev, img, im, 0));
  VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, 0, 0, img, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, {0}, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } }; VkImageView iv; CK(vkCreateImageView(dev, &vi, 0, &iv));
  VkAttachmentDescription ad = { 0, VK_FORMAT_R8G8B8A8_UNORM, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL };
  VkAttachmentReference ar = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL }; VkSubpassDescription sd = { 0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, 0, 1, &ar };
  VkRenderPassCreateInfo rpi = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, 0, 0, 1, &ad, 1, &sd }; VkRenderPass rp; CK(vkCreateRenderPass(dev, &rpi, 0, &rp));
  VkFramebufferCreateInfo fbi = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, 0, 0, rp, 1, &iv, W, H, 1 }; VkFramebuffer fbo; CK(vkCreateFramebuffer(dev, &fbi, 0, &fbo));
  VkPipelineShaderStageCreateInfo st[2] = { { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_VERTEX_BIT, mod(fs_vert_spv, fs_vert_spv_len), "main" },
    { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_FRAGMENT_BIT, mod(fs_frag_spv, fs_frag_spv_len), "main" } };
  VkPipelineVertexInputStateCreateInfo vis = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
  VkPipelineInputAssemblyStateCreateInfo ias = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, 0, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
  VkViewport vp = { 0, 0, W, H, 0, 1 }; VkRect2D sc = { {0, 0}, {W, H} };
  VkPipelineViewportStateCreateInfo vps = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, 0, 0, 1, &vp, 1, &sc };
  VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, 0, 0, 0, 0, VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE, 0, 0, 0, 0, 1 };
  VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, 0, 0, VK_SAMPLE_COUNT_1_BIT };
  VkPipelineColorBlendAttachmentState cba[2] = { { 0, 0, 0, 0, 0, 0, 0, 0xf }, { 1, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD, 0xf } };
  VkPipelineLayoutCreateInfo pli = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO }; VkPipelineLayout gl; CK(vkCreatePipelineLayout(dev, &pli, 0, &gl));
  for (int blend = 0; blend < 2; blend++) {
    VkPipelineColorBlendStateCreateInfo cbs = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, 0, 0, 0, 0, 1, &cba[blend] };
    VkGraphicsPipelineCreateInfo gpi = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, 0, 0, 2, st, &vis, &ias, 0, &vps, &rs, &ms, 0, &cbs, 0, gl, rp, 0 };
    VkPipeline gp; CK(vkCreateGraphicsPipelines(dev, 0, 1, &gpi, 0, &gp));
    best = 1e9; const uint32_t layers = 64;
    for (int r = 0; r < 5; r++) { begin(); VkRenderPassBeginInfo rbi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, 0, rp, fbo, sc };
      vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE); vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, gp); vkCmdDraw(cb, 3, layers * (4096 / W) * (4096 / W), 0, 0); vkCmdEndRenderPass(cb);
      double s = endsec(); if (s < best) best = s; }
    printf("fill rate RGBA8 %ux%u x%u %s: %.1f Gpix/s\n", W, H, layers, blend ? "alpha-blended" : "opaque", (double)W * H * layers * (4096 / W) * (4096 / W) / best / 1e9);
  }
  return 0;
}
