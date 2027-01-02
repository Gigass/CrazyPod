#ifndef EPUB_HOST_TEST_RBENDIAN_H
#define EPUB_HOST_TEST_RBENDIAN_H

#include <stdint.h>

/* Little-endian host assumed; glibc may already define these. */
#ifndef htole16
#define htole16(value) ((uint16_t)(value))
#endif
#ifndef htole32
#define htole32(value) ((uint32_t)(value))
#endif
#ifndef letoh16
#define letoh16(value) ((uint16_t)(value))
#endif
#ifndef letoh32
#define letoh32(value) ((uint32_t)(value))
#endif

#endif
