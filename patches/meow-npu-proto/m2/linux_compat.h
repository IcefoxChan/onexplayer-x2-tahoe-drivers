// linux_compat.h - minimal shim so the Linux ivpu register/API headers compile in an xnu kext
#pragma once
#include <stdint.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
#ifndef __packed
#define __packed __attribute__((packed))
#endif
#define __aligned(x) __attribute__((aligned(x)))
#define BIT(n) (1UL << (n))
#define BIT_ULL(n) (1ULL << (n))
#define BIT_MASK(n) (1UL << ((n) % 64))
#define GENMASK(h, l) (((~0UL) - (1UL << (l)) + 1) & (~0UL >> (63 - (h))))
#define GENMASK_ULL(h, l) (((~0ULL) - (1ULL << (l)) + 1) & (~0ULL >> (63 - (h))))
#define FIELD_PREP(mask, val) ((((u64)(val)) << __builtin_ctzll(mask)) & (mask))
#define FIELD_GET(mask, reg) ((((u64)(reg)) & (mask)) >> __builtin_ctzll(mask))
#define REG_FLD(REG, FLD) (REG##_##FLD##_MASK)
#define REG_FLD_NUM(REG, FLD, num) FIELD_PREP(REG##_##FLD##_MASK, num)
#define REG_GET_FLD(REG, FLD, val) FIELD_GET(REG##_##FLD##_MASK, val)
#define REG_CLR_FLD(REG, FLD, val) ((val) & ~(REG##_##FLD##_MASK))
#define REG_SET_FLD(REG, FLD, val) ((val) | (REG##_##FLD##_MASK))
#define REG_SET_FLD_NUM(REG, FLD, num, val) (((val) & ~(REG##_##FLD##_MASK)) | FIELD_PREP(REG##_##FLD##_MASK, num))
#define REG_TEST_FLD(REG, FLD, val) ((REG##_##FLD##_MASK) == ((val) & (REG##_##FLD##_MASK)))
#define REG_TEST_FLD_NUM(REG, FLD, num, val) ((num) == FIELD_GET(REG##_##FLD##_MASK, val))
#define SZ_4K 0x1000u
#define SZ_16K 0x4000u
#define SZ_64K 0x10000u
#define SZ_512K 0x80000u
#define SZ_1M 0x100000u
#define SZ_2M 0x200000u
#define SZ_64M 0x4000000u
#define SZ_256M 0x10000000u
#define SZ_2G 0x80000000ull
