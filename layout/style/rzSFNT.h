/* rzSFNT.h - SFNT (TrueType/OpenType) family renaming for Windows GDI.
   Replaces the name table of an untrusted font with a minimal format 0
   table (platform 3, encoding 1, language 0x0409) so the face can be
   registered under a private family name. */
#ifndef RZSFNT_H
#define RZSFNT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* RZRenameSFNT builds a renamed copy of the font in aData/aLength.
   aFamily is a short ASCII family name.
   Returns 1 on success with a malloc'ed font in *aOut / *aOutLength,
   0 on failure. */
int RZRenameSFNT(const unsigned char* aData, size_t aLength, const char* aFamily,
                 unsigned char** aOut, size_t* aOutLength);

#ifdef __cplusplus
}
#endif

#endif /* RZSFNT_H */
