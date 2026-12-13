// nvmtl_anon_shm.h - MeowXE3: Mesa anonymous files inside Seatbelt-sandboxed processes (Chrome/Electron GPU process, ...)
//
// Mesa's os_create_anonymous_file() (util/anon_file.c, Darwin branch) is mkostemp("$XDG_RUNTIME_DIR or
// confstr(_CS_DARWIN_USER_TEMP_DIR)/mesa-shared-<name>-XXXXXX") + unlink + ftruncate. ANV makes its 2 GiB "state table"
// that way in anv_state_table_init() (anv_allocator.c:137), on every vkCreateDevice. Chromium's GPU-process profile
// (and others) deny file-write-create in $TMPDIR, so mkostemp() fails with EPERM, vkCreateDevice returns
// VK_ERROR_INITIALIZATION_FAILED (-3), NVMTL refuses to be the Metal device and Chrome drops to --use-gl=disabled.
// Those profiles do allow ipc-posix-shm, so when mkostemp() of a mesa-shared-* template is denied we hand ANV an
// unlinked POSIX shared-memory object instead: same semantics for ANV (one ftruncate to the full size, then MAP_SHARED
// windows of it). The ICD's own import of mkostemp is rebound with nvmtl_rebind_import() (that one image only), so
// nothing else in the process changes and an unsandboxed process never takes the fallback.
// Off switch: NVMTL_NO_ANON_SHM=1. The proper upstream fix is the same fallback in util/anon_file.c.
#include <errno.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <stdatomic.h>

static _Atomic unsigned nvmtl_anon_ctr;
static _Atomic unsigned nvmtl_anon_used;

static int nvmtl_anon_mkostemp(char *tmpl, int flags)
{
    int fd = mkostemp(tmpl, flags);
    if (fd >= 0 || (errno != EPERM && errno != EACCES) || !tmpl || !strstr(tmpl, "mesa-shared"))
        return fd;
    int saved = errno;
    for (int i = 0; i < 64; i++) {
        char name[32]; /* PSHMNAMLEN is 31 */
        snprintf(name, sizeof name, "/nvmtl.%d.%u", (int)getpid(), atomic_fetch_add(&nvmtl_anon_ctr, 1u));
        fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
        if (fd >= 0) {
            shm_unlink(name);
            if (flags & O_CLOEXEC)
                fcntl(fd, F_SETFD, FD_CLOEXEC);
            if (atomic_fetch_add(&nvmtl_anon_used, 1u) == 0)
                nvlog("vk: sandbox denied mkostemp(%s) (errno %d) - Mesa anonymous files are POSIX shm objects in this process", tmpl, saved);
            return fd;
        }
        if (errno != EEXIST)
            break;
    }
    nvlog("vk: sandbox denied mkostemp(%s) (errno %d) and shm_open failed (errno %d) - vkCreateDevice will fail", tmpl, saved, errno);
    errno = saved;
    return -1;
}


