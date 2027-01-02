#include "rzWOFF.h"

#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define RZWOFF_HEADER_SIZE       44u
#define RZWOFF_SFNT_HEADER_SIZE  12u
#define RZWOFF_WOFF_DIR_ENTRY    20u
#define RZWOFF_SFNT_DIR_ENTRY    16u
#define RZWOFF_MAX_TABLES        4095u
#define RZWOFF_MAX_OUTPUT        (16u * 1024u * 1024u)

static unsigned int RZWOFFReadU16(const unsigned char* aData)
{
    return ((unsigned int)aData[0] << 8) | (unsigned int)aData[1];
}

static unsigned int RZWOFFReadU32(const unsigned char* aData)
{
    return ((unsigned int)aData[0] << 24) |
           ((unsigned int)aData[1] << 16) |
           ((unsigned int)aData[2] << 8) |
           (unsigned int)aData[3];
}

static void RZWOFFWriteU16(unsigned char* aData, unsigned int aValue)
{
    aData[0] = (unsigned char)((aValue >> 8) & 0xFFu);
    aData[1] = (unsigned char)(aValue & 0xFFu);
}

static void RZWOFFWriteU32(unsigned char* aData, unsigned int aValue)
{
    aData[0] = (unsigned char)((aValue >> 24) & 0xFFu);
    aData[1] = (unsigned char)((aValue >> 16) & 0xFFu);
    aData[2] = (unsigned char)((aValue >> 8) & 0xFFu);
    aData[3] = (unsigned char)(aValue & 0xFFu);
}

/* Check aOffset + aLength <= aTotalLength without overflowing size_t. */
static int RZWOFFIsInRange(unsigned int aOffset, unsigned int aLength,
                           size_t aTotalLength)
{
    if ((size_t)aOffset > aTotalLength) {
        return 0;
    }
    if ((size_t)aLength > aTotalLength - (size_t)aOffset) {
        return 0;
    }
    return 1;
}

int RZDecodeWOFF(const unsigned char* aData, size_t aLength,
                 unsigned char** aOut, size_t* aOutLength)
{
    unsigned int flavor;
    unsigned int woffLength;
    unsigned int numTables;
    unsigned int reserved;
    unsigned int totalSfntSize;
    unsigned int metaOffset;
    unsigned int metaLength;
    unsigned int metaOrigLength;
    unsigned int privOffset;
    unsigned int privLength;
    unsigned int dirSize;
    unsigned int dirEnd;
    unsigned int headerSize;
    unsigned int totalOut;
    unsigned int i;
    unsigned int tag;
    unsigned int offset;
    unsigned int compLength;
    unsigned int origLength;
    unsigned int origChecksum;
    unsigned int padded;
    unsigned int searchRange;
    unsigned int entrySelector;
    unsigned int rangeShift;
    unsigned int destOffset;
    size_t fileLength;
    unsigned char* out;
    unsigned char* dest;
    const unsigned char* entry;
    const unsigned char* src;
    uLongf destLen;
    int zresult;

    if (aOut != NULL) {
        *aOut = NULL;
    }
    if (aOutLength != NULL) {
        *aOutLength = 0;
    }

    if (aData == NULL || aOut == NULL || aOutLength == NULL) {
        return 0;
    }
    if (aLength < (size_t)RZWOFF_HEADER_SIZE) {
        return 0;
    }

    if (RZWOFFReadU32(aData) != 0x774F4646u) { /* "wOFF" */
        return 0;
    }

    flavor = RZWOFFReadU32(aData + 4);
    woffLength = RZWOFFReadU32(aData + 8);
    numTables = RZWOFFReadU16(aData + 12);
    reserved = RZWOFFReadU16(aData + 14);
    totalSfntSize = RZWOFFReadU32(aData + 16);

    if (woffLength < RZWOFF_HEADER_SIZE) {
        return 0;
    }
    if ((size_t)woffLength > aLength) {
        return 0;
    }
    fileLength = (size_t)woffLength;

    if (reserved != 0u) {
        return 0;
    }
    if (numTables == 0u || numTables > RZWOFF_MAX_TABLES) {
        return 0;
    }

    dirSize = numTables * RZWOFF_WOFF_DIR_ENTRY;
    if ((size_t)RZWOFF_HEADER_SIZE + (size_t)dirSize > fileLength) {
        return 0;
    }
    dirEnd = RZWOFF_HEADER_SIZE + dirSize;

    headerSize = RZWOFF_SFNT_HEADER_SIZE + numTables * RZWOFF_SFNT_DIR_ENTRY;
    if (headerSize > RZWOFF_MAX_OUTPUT) {
        return 0;
    }

    /* Metadata and private blocks are not needed for the sfnt, but their
       declared ranges are still checked against the WOFF file length. */
    metaOffset = RZWOFFReadU32(aData + 24);
    metaLength = RZWOFFReadU32(aData + 28);
    metaOrigLength = RZWOFFReadU32(aData + 32);
    privOffset = RZWOFFReadU32(aData + 36);
    privLength = RZWOFFReadU32(aData + 40);

    if (metaOffset != 0u || metaLength != 0u || metaOrigLength != 0u) {
        if (metaOffset == 0u) {
            return 0;
        }
        if (!RZWOFFIsInRange(metaOffset, metaLength, fileLength)) {
            return 0;
        }
    }
    if (privOffset != 0u || privLength != 0u) {
        if (privOffset == 0u) {
            return 0;
        }
        if (!RZWOFFIsInRange(privOffset, privLength, fileLength)) {
            return 0;
        }
    }

    /* First pass: validate every table entry and calculate output size. */
    totalOut = headerSize;
    for (i = 0; i < numTables; ++i) {
        entry = aData + RZWOFF_HEADER_SIZE + i * RZWOFF_WOFF_DIR_ENTRY;
        offset = RZWOFFReadU32(entry + 4);
        compLength = RZWOFFReadU32(entry + 8);
        origLength = RZWOFFReadU32(entry + 12);

        if (compLength > origLength) {
            return 0;
        }
        if (compLength == 0u && origLength != 0u) {
            return 0;
        }
        if (!RZWOFFIsInRange(offset, compLength, fileLength)) {
            return 0;
        }
        if (compLength != 0u && offset < dirEnd) {
            return 0;
        }

        if (origLength > 0xFFFFFFFCu) {
            return 0;
        }
        padded = (origLength + 3u) & 0xFFFFFFFCu;
        if (padded > RZWOFF_MAX_OUTPUT - totalOut) {
            return 0;
        }
        totalOut += padded;
    }

    if (totalOut > RZWOFF_MAX_OUTPUT) {
        return 0;
    }
    if (totalSfntSize != totalOut) {
        return 0;
    }

    out = (unsigned char*)malloc((size_t)totalOut);
    if (out == NULL) {
        return 0;
    }

    /* Rebuild the sfnt offset table. */
    searchRange = 1u;
    entrySelector = 0u;
    while (searchRange * 2u <= numTables) {
        searchRange *= 2u;
        entrySelector++;
    }
    rangeShift = numTables * 16u - searchRange * 16u;
    searchRange *= 16u;

    RZWOFFWriteU32(out, flavor);
    RZWOFFWriteU16(out + 4, numTables);
    RZWOFFWriteU16(out + 6, searchRange);
    RZWOFFWriteU16(out + 8, entrySelector);
    RZWOFFWriteU16(out + 10, rangeShift);

    /* Second pass: build the sfnt table directory and materialize tables
       in the same order as the WOFF directory. */
    destOffset = headerSize;
    for (i = 0; i < numTables; ++i) {
        entry = aData + RZWOFF_HEADER_SIZE + i * RZWOFF_WOFF_DIR_ENTRY;
        tag = RZWOFFReadU32(entry);
        offset = RZWOFFReadU32(entry + 4);
        compLength = RZWOFFReadU32(entry + 8);
        origLength = RZWOFFReadU32(entry + 12);
        origChecksum = RZWOFFReadU32(entry + 16);

        if (origLength > 0xFFFFFFFCu) {
            free(out);
            return 0;
        }
        padded = (origLength + 3u) & 0xFFFFFFFCu;

        RZWOFFWriteU32(out + RZWOFF_SFNT_HEADER_SIZE +
                       i * RZWOFF_SFNT_DIR_ENTRY, tag);
        RZWOFFWriteU32(out + RZWOFF_SFNT_HEADER_SIZE +
                       i * RZWOFF_SFNT_DIR_ENTRY + 4u, origChecksum);
        RZWOFFWriteU32(out + RZWOFF_SFNT_HEADER_SIZE +
                       i * RZWOFF_SFNT_DIR_ENTRY + 8u, destOffset);
        RZWOFFWriteU32(out + RZWOFF_SFNT_HEADER_SIZE +
                       i * RZWOFF_SFNT_DIR_ENTRY + 12u, origLength);

        src = aData + offset;
        dest = out + destOffset;

        if (compLength < origLength) {
            destLen = (uLongf)origLength;
            zresult = uncompress((Bytef*)dest, &destLen,
                                 (Bytef*)src, (uLong)compLength);
            if (zresult != Z_OK || destLen != (uLongf)origLength) {
                free(out);
                return 0;
            }
        } else {
            if (origLength != 0u) {
                memcpy(dest, src, (size_t)origLength);
            }
        }

        if (padded > origLength) {
            memset(dest + origLength, 0, (size_t)(padded - origLength));
        }

        destOffset += padded;
    }

    *aOut = out;
    *aOutLength = (size_t)totalOut;
    return 1;
}


