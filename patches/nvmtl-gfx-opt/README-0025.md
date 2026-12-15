# NVMTL gfx-opt 0025: WindowServer high-priority GPU queue

nvmtl_vk.c device creation: in WindowServer only, chain VkDeviceQueueGlobalPriorityCreateInfoKHR (HIGH) to the queue
create info (ANV honours it without the extension enabled; xe exec queue priority HIGH). If vkCreateDevice fails
(VK_ERROR_NOT_PERMITTED on kernels before MeowXE3 1.0.35) it is created again at normal priority. Logged in
WindowServer's nvmtl.log: "vk: gfx-opt 0025: high-priority queue ON (0)".
Off: touch /var/db/nvmtl-g25-prio-off, then reboot (read when WindowServer starts).
Like macOS giving the compositor GPU priority: WindowServer's composites no longer queue behind Chrome's or the decoder's work.
On the X2 2026-12-15: deployed 04:50 PST, backup ~/meowxe3-backups/nvmtl-pre-20261215-045016 (0024); "ON (0)" after reboot; vth ok.
Rollback: bash ~/sbtest/deploy42.sh ~/sbtest/cpuopt/NVMTLDriver.0024 (WindowServer picks it up at the next reboot).
Not done: mapping -[MTLCommandQueue setGPUPriority:] (still logs "unavailable", returns NO).
