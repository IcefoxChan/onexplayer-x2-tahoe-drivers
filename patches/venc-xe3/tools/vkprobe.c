#include <vulkan/vulkan.h>
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv) {
  void *h = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL); if (!h) { printf("dlopen: %s\n", dlerror()); return 1; }
  PFN_vkGetInstanceProcAddr g = (PFN_vkGetInstanceProcAddr)dlsym(h, "vk_icdGetInstanceProcAddr");
  PFN_vkCreateInstance ci = (PFN_vkCreateInstance)g(NULL, "vkCreateInstance");
  VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3 };
  VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
  VkInstance inst; if (ci(&ici, NULL, &inst)) { printf("no instance\n"); return 1; }
  PFN_vkEnumeratePhysicalDevices ep = (PFN_vkEnumeratePhysicalDevices)g(inst, "vkEnumeratePhysicalDevices");
  VkPhysicalDevice pd[4]; uint32_t n = 4; ep(inst, &n, pd);
  PFN_vkGetPhysicalDeviceProperties gp = (PFN_vkGetPhysicalDeviceProperties)g(inst, "vkGetPhysicalDeviceProperties");
  PFN_vkEnumerateDeviceExtensionProperties ee = (PFN_vkEnumerateDeviceExtensionProperties)g(inst, "vkEnumerateDeviceExtensionProperties");
  PFN_vkGetPhysicalDeviceQueueFamilyProperties2 qf = (PFN_vkGetPhysicalDeviceQueueFamilyProperties2)g(inst, "vkGetPhysicalDeviceQueueFamilyProperties2");
  for (uint32_t i = 0; i < n; i++) {
    VkPhysicalDeviceProperties p; gp(pd[i], &p); printf("dev %s id %04x api %u.%u\n", p.deviceName, p.deviceID, VK_VERSION_MAJOR(p.apiVersion), VK_VERSION_MINOR(p.apiVersion));
    uint32_t ne = 0; ee(pd[i], NULL, &ne, NULL); VkExtensionProperties ex[400]; if (ne > 400) ne = 400; ee(pd[i], NULL, &ne, ex);
    for (uint32_t k = 0; k < ne; k++) if (strstr(ex[k].extensionName, "video")) printf("  %s\n", ex[k].extensionName);
    uint32_t nq = 0; qf(pd[i], &nq, NULL); VkQueueFamilyProperties2 q[16]; VkQueueFamilyVideoPropertiesKHR qv[16];
    for (uint32_t k = 0; k < nq && k < 16; k++) { qv[k] = (VkQueueFamilyVideoPropertiesKHR){ .sType = VK_STRUCTURE_TYPE_QUEUE_FAMILY_VIDEO_PROPERTIES_KHR }; q[k] = (VkQueueFamilyProperties2){ .sType = VK_STRUCTURE_TYPE_QUEUE_FAMILY_PROPERTIES_2, .pNext = &qv[k] }; }
    qf(pd[i], &nq, q);
    for (uint32_t k = 0; k < nq; k++) printf("  qf%u flags 0x%x count %u videoOps 0x%x\n", k, q[k].queueFamilyProperties.queueFlags, q[k].queueFamilyProperties.queueCount, qv[k].videoCodecOperations);
  }
  return 0;
}