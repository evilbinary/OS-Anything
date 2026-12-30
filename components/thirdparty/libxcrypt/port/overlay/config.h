/* Minimal musl/aarch64 config for libxcrypt 4.5.2 (generated from build-aux). */
#ifndef _CRYPT_CONFIG_H
#define _CRYPT_CONFIG_H 1

#define ENABLE_FAILURE_TOKENS 1
#define ENABLE_OBSOLETE_API 0
#define ENABLE_OBSOLETE_API_ENOSYS 0
#define ENDIANNESS_IS_BIG (BYTE_ORDER == BIG_ENDIAN)
#define ENDIANNESS_IS_LITTLE (BYTE_ORDER == LITTLE_ENDIAN)
#define ENDIANNESS_IS_PDP (BYTE_ORDER == PDP_ENDIAN)

#define HAVE_ENDIAN_H 1
#define HAVE_EXPLICIT_BZERO 1
#define HAVE_FCNTL_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_MAX_ALIGN_T 1
#define HAVE_STDBOOL_H 1
#define HAVE_STDINT_H 1
#define HAVE_STDIO_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRINGS_H 1
#define HAVE_STRING_H 1
#define HAVE_SYS_PARAM_H 1
#define HAVE_SYS_STAT_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_UNISTD_H 1
#define HAVE_WCHAR_H 1
#define HAVE__STATIC_ASSERT 1
#define LT_OBJDIR ".libs/"
#define PACKAGE "libxcrypt"
#define PACKAGE_BUGREPORT "https://github.com/besser82/libxcrypt/issues"
#define PACKAGE_NAME "xcrypt"
#define PACKAGE_STRING "xcrypt 4.5.2"
#define PACKAGE_TARNAME "libxcrypt"
#define PACKAGE_URL "https://github.com/besser82/libxcrypt"
#define PACKAGE_VERSION "4.5.2"
#define STDC_HEADERS 1
#define SYMVER_FLOOR XCRYPT_2.0
#define VERSION "4.5.2"
#define _FILE_OFFSET_BITS 64
#define alignas(n) _Alignas(n)
#define alignof(thing) _Alignof(thing)

#ifndef _GNU_SOURCE
# define _GNU_SOURCE 1
#endif

#endif /* config.h */
