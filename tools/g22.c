#include <libproc.h>
#include <sys/proc_info.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int c, char **v) { int pid = atoi(v[1]); uint64_t th[512];
  int n = proc_pidinfo(pid, PROC_PIDLISTTHREADS, 0, th, sizeof th); if (n <= 0) { perror("list"); return 1; }
  n /= sizeof(uint64_t);
  for (int i = 0; i < n; i++) { struct proc_threadinfo ti; if (proc_pidinfo(pid, PROC_PIDTHREADINFO, th[i], &ti, sizeof ti) > 0 && !strncmp(ti.pth_name, "nvg22", 5)) printf("%s\n", ti.pth_name); }
  return 0; }
