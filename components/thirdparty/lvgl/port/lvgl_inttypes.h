/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-29
 *
 * Minimal freestanding <inttypes.h> format macros for LVGL.  The libuser
 * builds are freestanding and some host ELF targets have no system libc
 * headers; LVGL only needs the PRI and SCN macros from this header.
 */

#ifndef OA_LVGL_INTTYPES_H
#define OA_LVGL_INTTYPES_H

#include <stdint.h>

#ifndef PRId8
#define PRId8 "d"
#endif
#ifndef PRId16
#define PRId16 "d"
#endif
#ifndef PRId32
#define PRId32 "d"
#endif
#ifndef PRId64
#if defined(__INT64_FMTd__)
#define PRId64 __INT64_FMTd__
#elif defined(__SIZEOF_LONG__) && __SIZEOF_LONG__ == 8
#define PRId64 "ld"
#else
#define PRId64 "lld"
#endif
#endif

#ifndef PRIi8
#define PRIi8 "i"
#endif
#ifndef PRIi16
#define PRIi16 "i"
#endif
#ifndef PRIi32
#define PRIi32 "i"
#endif
#ifndef PRIi64
#if defined(__INT64_FMTi__)
#define PRIi64 __INT64_FMTi__
#elif defined(__SIZEOF_LONG__) && __SIZEOF_LONG__ == 8
#define PRIi64 "li"
#else
#define PRIi64 "lli"
#endif
#endif

#ifndef PRIo8
#define PRIo8 "o"
#endif
#ifndef PRIo16
#define PRIo16 "o"
#endif
#ifndef PRIo32
#define PRIo32 "o"
#endif
#ifndef PRIo64
#if defined(__UINT64_FMTo__)
#define PRIo64 __UINT64_FMTo__
#elif defined(__SIZEOF_LONG__) && __SIZEOF_LONG__ == 8
#define PRIo64 "lo"
#else
#define PRIo64 "llo"
#endif
#endif

#ifndef PRIu8
#define PRIu8 "u"
#endif
#ifndef PRIu16
#define PRIu16 "u"
#endif
#ifndef PRIu32
#define PRIu32 "u"
#endif
#ifndef PRIu64
#if defined(__UINT64_FMTu__)
#define PRIu64 __UINT64_FMTu__
#elif defined(__SIZEOF_LONG__) && __SIZEOF_LONG__ == 8
#define PRIu64 "lu"
#else
#define PRIu64 "llu"
#endif
#endif

#ifndef PRIx8
#define PRIx8 "x"
#endif
#ifndef PRIx16
#define PRIx16 "x"
#endif
#ifndef PRIx32
#define PRIx32 "x"
#endif
#ifndef PRIx64
#if defined(__UINT64_FMTx__)
#define PRIx64 __UINT64_FMTx__
#elif defined(__SIZEOF_LONG__) && __SIZEOF_LONG__ == 8
#define PRIx64 "lx"
#else
#define PRIx64 "llx"
#endif
#endif

#ifndef PRIX8
#define PRIX8 "X"
#endif
#ifndef PRIX16
#define PRIX16 "X"
#endif
#ifndef PRIX32
#define PRIX32 "X"
#endif
#ifndef PRIX64
#if defined(__UINT64_FMTX__)
#define PRIX64 __UINT64_FMTX__
#elif defined(__SIZEOF_LONG__) && __SIZEOF_LONG__ == 8
#define PRIX64 "lX"
#else
#define PRIX64 "llX"
#endif
#endif

#ifndef PRIdLEAST8
#define PRIdLEAST8 PRId8
#define PRIdLEAST16 PRId16
#define PRIdLEAST32 PRId32
#define PRIdLEAST64 PRId64
#define PRIiLEAST8 PRIi8
#define PRIiLEAST16 PRIi16
#define PRIiLEAST32 PRIi32
#define PRIiLEAST64 PRIi64
#define PRIoLEAST8 PRIo8
#define PRIoLEAST16 PRIo16
#define PRIoLEAST32 PRIo32
#define PRIoLEAST64 PRIo64
#define PRIuLEAST8 PRIu8
#define PRIuLEAST16 PRIu16
#define PRIuLEAST32 PRIu32
#define PRIuLEAST64 PRIu64
#define PRIxLEAST8 PRIx8
#define PRIxLEAST16 PRIx16
#define PRIxLEAST32 PRIx32
#define PRIxLEAST64 PRIx64
#define PRIXLEAST8 PRIX8
#define PRIXLEAST16 PRIX16
#define PRIXLEAST32 PRIX32
#define PRIXLEAST64 PRIX64
#endif

#ifndef PRIdFAST8
#define PRIdFAST8 PRId8
#define PRIdFAST16 PRId16
#define PRIdFAST32 PRId32
#define PRIdFAST64 PRId64
#define PRIiFAST8 PRIi8
#define PRIiFAST16 PRIi16
#define PRIiFAST32 PRIi32
#define PRIiFAST64 PRIi64
#define PRIoFAST8 PRIo8
#define PRIoFAST16 PRIo16
#define PRIoFAST32 PRIo32
#define PRIoFAST64 PRIo64
#define PRIuFAST8 PRIu8
#define PRIuFAST16 PRIu16
#define PRIuFAST32 PRIu32
#define PRIuFAST64 PRIu64
#define PRIxFAST8 PRIx8
#define PRIxFAST16 PRIx16
#define PRIxFAST32 PRIx32
#define PRIxFAST64 PRIx64
#define PRIXFAST8 PRIX8
#define PRIXFAST16 PRIX16
#define PRIXFAST32 PRIX32
#define PRIXFAST64 PRIX64
#endif

#ifndef PRIdPTR
#if defined(__INTPTR_FMTd__)
#define PRIdPTR __INTPTR_FMTd__
#else
#define PRIdPTR PRId64
#endif
#define PRIiPTR PRIdPTR
#if defined(__UINTPTR_FMTo__)
#define PRIoPTR __UINTPTR_FMTo__
#define PRIuPTR __UINTPTR_FMTu__
#define PRIxPTR __UINTPTR_FMTx__
#define PRIXPTR __UINTPTR_FMTX__
#else
#define PRIoPTR PRIo64
#define PRIuPTR PRIu64
#define PRIxPTR PRIx64
#define PRIXPTR PRIX64
#endif
#endif

#ifndef PRIdMAX
#define PRIdMAX PRId64
#define PRIiMAX PRIi64
#define PRIoMAX PRIo64
#define PRIuMAX PRIu64
#define PRIxMAX PRIx64
#define PRIXMAX PRIX64
#endif

#ifndef SCNd8
#define SCNd8 "hhd"
#define SCNd16 "hd"
#define SCNd32 PRId32
#define SCNd64 PRId64
#define SCNi8 "hhi"
#define SCNi16 "hi"
#define SCNi32 PRIi32
#define SCNi64 PRIi64
#define SCNo8 "hho"
#define SCNo16 "ho"
#define SCNo32 PRIo32
#define SCNo64 PRIo64
#define SCNu8 "hhu"
#define SCNu16 "hu"
#define SCNu32 PRIu32
#define SCNu64 PRIu64
#define SCNx8 "hhx"
#define SCNx16 "hx"
#define SCNx32 PRIx32
#define SCNx64 PRIx64
#define SCNdLEAST8 SCNd8
#define SCNdLEAST16 SCNd16
#define SCNdLEAST32 SCNd32
#define SCNdLEAST64 SCNd64
#define SCNdFAST8 SCNd8
#define SCNdFAST16 SCNd16
#define SCNdFAST32 SCNd32
#define SCNdFAST64 SCNd64
#define SCNuLEAST8 SCNu8
#define SCNuLEAST16 SCNu16
#define SCNuLEAST32 SCNu32
#define SCNuLEAST64 SCNu64
#define SCNuFAST8 SCNu8
#define SCNuFAST16 SCNu16
#define SCNuFAST32 SCNu32
#define SCNuFAST64 SCNu64
#define SCNdPTR PRIdPTR
#define SCNoPTR PRIoPTR
#define SCNuPTR PRIuPTR
#define SCNxPTR PRIxPTR
#define SCNdMAX SCNd64
#define SCNuMAX SCNu64
#endif

#endif /* OA_LVGL_INTTYPES_H */
