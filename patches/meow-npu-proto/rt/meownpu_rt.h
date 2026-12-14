#pragma once
#include <stdint.h>
enum { kMrtBoFw = 0, kMrtBoShave = 1, kMrtBoDma = 2 };
#ifdef __cplusplus
extern "C" {
#endif
typedef struct mrt_model mrt_model;
int mrt_open(void);
void mrt_close(void);
int mrt_state(uint32_t *bootCount);   /* 0 off 1 powered 2 booted 3 failed 4 warm-sleep */
int mrt_wake(void);
int mrt_sleepwarm(void);
mrt_model *mrt_load(const char *blob, uint32_t fwNnrtVer, uint64_t inferenceId);
int mrt_num_io(mrt_model *m, int out);
void *mrt_io(mrt_model *m, int out, int i, uint32_t *bytes);
int mrt_run(mrt_model *m, uint32_t timeoutUs, uint64_t *ns);
void mrt_unload(mrt_model *m);
void mrt_debug_dump(void);
const char *mrt_io_name(mrt_model *m, int out, int i);
#ifdef __cplusplus
}
#endif

