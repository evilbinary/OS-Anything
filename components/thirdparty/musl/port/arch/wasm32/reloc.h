/*
 * OS-Anything
 * SPDX-License-Identifier: Apache-2.0
 *
 * Dynamic linker relocation identifiers for the single-file wasm32 build.
 * The browser bundle links all code statically; these values only satisfy
 * the shared dynlink compilation unit.
 */

#define LDSO_ARCH "wasm32"

#define TPOFF_K 0

#define REL_SYMBOLIC 1
#define REL_GOT 2
#define REL_PLT 3
#define REL_RELATIVE 4
#define REL_OFFSET32 5
#define REL_COPY 6
#define REL_DTPMOD 7
#define REL_DTPOFF 8
#define REL_TPOFF 9
#define REL_TLSDESC 10

#define CRTJMP(pc, sp) do { (void)(pc); (void)(sp); __builtin_trap(); } while (0)
