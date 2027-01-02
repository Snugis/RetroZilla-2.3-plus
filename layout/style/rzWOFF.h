#ifndef RZWOFF_H
#define RZWOFF_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Unpack a WOFF 1.0 font into an in-memory sfnt (TrueType/OpenType) font.
   Returns 1 on success. On success, *aOut is allocated with malloc and is
   owned by the caller; *aOutLength is the size of the returned buffer.
   Returns 0 on failure and leaves *aOut as NULL and *aOutLength as 0. */
int RZDecodeWOFF(const unsigned char* aData, size_t aLength,
                 unsigned char** aOut, size_t* aOutLength);

#ifdef __cplusplus
}
#endif

#endif /* RZWOFF_H */
