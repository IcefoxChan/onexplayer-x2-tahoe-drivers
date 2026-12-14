#include <vulkan/vulkan.h>
#include <dlfcn.h>
#include <stdio.h>
int main(int argc, char **argv) {
  void *h = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
  PFN_vkGetInstanceProcAddr g = (PFN_vkGetInstanceProcAddr)dlsym(h, "vk_icdGetInstanceProcAddr");
  VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3 };
  VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
  VkInstance inst; ((PFN_vkCreateInstance)g(NULL, "vkCreateInstance"))(&ici, NULL, &inst);
  VkPhysicalDevice pd; uint32_t n = 1; ((PFN_vkEnumeratePhysicalDevices)g(inst, "vkEnumeratePhysicalDevices"))(inst, &n, &pd);
  PFN_vkGetPhysicalDeviceVideoCapabilitiesKHR cap = (PFN_vkGetPhysicalDeviceVideoCapabilitiesKHR)g(inst, "vkGetPhysicalDeviceVideoCapabilitiesKHR");
  for (int c = 0; c < 2; c++) {
    VkVideoEncodeH264ProfileInfoKHR p264 = { .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_PROFILE_INFO_KHR, .stdProfileIdc = STD_VIDEO_H264_PROFILE_IDC_HIGH };
    VkVideoEncodeH265ProfileInfoKHR p265 = { .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H265_PROFILE_INFO_KHR, .stdProfileIdc = STD_VIDEO_H265_PROFILE_IDC_MAIN };
    VkVideoProfileInfoKHR prof = { .sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_INFO_KHR, .pNext = c ? (void*)&p265 : (void*)&p264,
      .videoCodecOperation = c ? VK_VIDEO_CODEC_OPERATION_ENCODE_H265_BIT_KHR : VK_VIDEO_CODEC_OPERATION_ENCODE_H264_BIT_KHR,
      .chromaSubsampling = VK_VIDEO_CHROMA_SUBSAMPLING_420_BIT_KHR, .lumaBitDepth = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR, .chromaBitDepth = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR };
    VkVideoEncodeH264CapabilitiesKHR c264 = { .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_CAPABILITIES_KHR };
    VkVideoEncodeH265CapabilitiesKHR c265 = { .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H265_CAPABILITIES_KHR };
    VkVideoEncodeCapabilitiesKHR ec = { .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_CAPABILITIES_KHR, .pNext = c ? (void*)&c265 : (void*)&c264 };
    VkVideoCapabilitiesKHR vc = { .sType = VK_STRUCTURE_TYPE_VIDEO_CAPABILITIES_KHR, .pNext = &ec };
    VkResult r = cap(pd, &prof, &vc);
    printf("%s r=%d maxExtent %ux%u dpb %u refs %u rcModes 0x%x maxBitrate %llu qualityLevels %u maxRCLayers %u\n", c ? "H265" : "H264", r,
      vc.maxCodedExtent.width, vc.maxCodedExtent.height, vc.maxDpbSlots, vc.maxActiveReferencePictures, ec.rateControlModes, (unsigned long long)ec.maxBitrate, ec.maxQualityLevels, ec.maxRateControlLayers);
    if (!c) printf("  h264 flags 0x%x maxP %u maxB %u L1 %u minQp %d maxQp %d\n", c264.flags, c264.maxPPictureL0ReferenceCount, c264.maxBPictureL0ReferenceCount, c264.maxL1ReferenceCount, c264.minQp, c264.maxQp);
    else printf("  h265 flags 0x%x maxP %u maxB %u L1 %u minQp %d maxQp %d\n", c265.flags, c265.maxPPictureL0ReferenceCount, c265.maxBPictureL0ReferenceCount, c265.maxL1ReferenceCount, c265.minQp, c265.maxQp);
  }
  return 0;
}