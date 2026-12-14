#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <libgen.h>
#include <stdarg.h>
#include <stdio.h>
void nvlog(const char *fmt, ...) { va_list ap; va_start(ap, fmt); fprintf(stderr, "[nvlog] "); vfprintf(stderr, fmt, ap); fprintf(stderr, "\n"); va_end(ap); }
#define MEOW_HWDEC_TEST 1
#include "nvmtl_intel_hwdec.inc.m"
