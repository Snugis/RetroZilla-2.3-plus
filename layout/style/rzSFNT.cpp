/* rzSFNT.cpp - SFNT (TrueType/OpenType) family renaming for Windows GDI.
   Rebuilds an untrusted font with a minimal format 0 name table so that the
   face can be registered under a private family name. Compiles with MSVC 6.
   Only stdlib.h, string.h and stddef.h are used. */

#include "rzSFNT.h"
#include <stdlib.h>
#include <string.h>
#include <stddef.h>

#define RZ_MAX_INPUT   (16u * 1024u * 1024u)   /* input size cap: 16 MB */
#define RZ_MAX_OUTPUT  (64u * 1024u * 1024u)   /* output size cap: overflow guard */
#define RZ_MAX_TABLES  4094u                   /* keeps sfnt searchRange in 16 bits */
#define RZ_MAX_NAME    1024u                   /* name table buffer (worst case ~616) */

/* sfnt versions and tags, big-endian values */
#define RZ_VER_TRUETYPE 0x00010000u
#define RZ_VER_OTTO     0x4F54544Fu   /* 'OTTO' */
#define RZ_VER_TRUE     0x74727565u   /* 'true' */
#define RZ_TAG_HEAD     0x68656164u   /* 'head' */
#define RZ_TAG_MAXP     0x6D617870u   /* 'maxp' */
#define RZ_TAG_CMAP     0x636D6170u   /* 'cmap' */
#define RZ_TAG_HHEA     0x68686561u   /* 'hhea' */
#define RZ_TAG_NAME     0x6E616D65u   /* 'name' */
#define RZ_TAG_OS2      0x4F532F32u   /* 'OS/2' */
#define RZ_NOT_FOUND    0xFFFFFFFFu

typedef struct RZTableEntry {
    unsigned int tag;
    unsigned int offset;      /* source offset in the input font */
    unsigned int length;      /* table length in bytes */
    unsigned int newOffset;   /* offset in the output font */
    unsigned int checksum;    /* checksum of the output table */
} RZTableEntry;

static unsigned int RZReadBE16(const unsigned char* aP)
{
    return ((unsigned int)aP[0] << 8) | (unsigned int)aP[1];
}

static unsigned int RZReadBE32(const unsigned char* aP)
{
    return ((unsigned int)aP[0] << 24) | ((unsigned int)aP[1] << 16) |
           ((unsigned int)aP[2] << 8) | (unsigned int)aP[3];
}

static void RZWriteBE16(unsigned char* aP, unsigned int aValue)
{
    aP[0] = (unsigned char)((aValue >> 8) & 0xFFu);
    aP[1] = (unsigned char)(aValue & 0xFFu);
}

static void RZWriteBE32(unsigned char* aP, unsigned int aValue)
{
    aP[0] = (unsigned char)((aValue >> 24) & 0xFFu);
    aP[1] = (unsigned char)((aValue >> 16) & 0xFFu);
    aP[2] = (unsigned char)((aValue >> 8) & 0xFFu);
    aP[3] = (unsigned char)(aValue & 0xFFu);
}

/* OpenType table checksum: sum of big-endian 32-bit words, zero padded. */
static unsigned int RZChecksum(const unsigned char* aData, unsigned int aLength)
{
    unsigned int sum = 0;
    unsigned int word;
    unsigned int i = 0;

    while (i + 4u <= aLength) {
        sum += RZReadBE32(aData + i);
        i += 4u;
    }
    if (i < aLength) {
        word = 0;
        word |= (unsigned int)aData[i] << 24;
        if (i + 1u < aLength) word |= (unsigned int)aData[i + 1u] << 16;
        if (i + 2u < aLength) word |= (unsigned int)aData[i + 2u] << 8;
        sum += word;
    }
    return sum;
}

static int RZCompareEntries(const void* aA, const void* aB)
{
    const RZTableEntry* ea = (const RZTableEntry*)aA;
    const RZTableEntry* eb = (const RZTableEntry*)aB;

    if (ea->tag < eb->tag) return -1;
    if (ea->tag > eb->tag) return 1;
    return 0;
}
/* Builds a PostScript name: ASCII letters, digits and '-', at most 63 chars.
   aOut must hold at least 64 bytes. */
static void RZMakePSName(const char* aFamily, size_t aFamLen, char* aOut)
{
    char base[56];         /* sanitized family: at most 54 chars */
    unsigned int bn = 0;
    unsigned int n = 0;
    size_t i;
    unsigned char c;

    base[0] = 0;
    for (i = 0; i < aFamLen && bn < 54u; i++) {
        c = (unsigned char)aFamily[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-') {
            base[bn] = (char)c;
            bn++;
        }
    }
    while (bn > 0 && base[bn - 1u] == '-') bn--;   /* no trailing hyphen */
    base[bn] = 0;

    /* PostScript names must start with a letter */
    if (bn == 0 || (base[0] >= '0' && base[0] <= '9') || base[0] == '-') {
        aOut[n] = 'F';
        n++;
    }
    memcpy(aOut + n, base, bn);
    n += bn;
    memcpy(aOut + n, "-Regular", 8u);
    n += 8u;
    aOut[n] = 0;
}

/* Writes an ASCII string as UTF-16BE; aByteLen is strlen * 2. */
static void RZWriteUTF16BE(unsigned char* aDst, const char* aStr, unsigned int aByteLen)
{
    unsigned int i;

    for (i = 0; i < aByteLen; i += 2u) {
        aDst[i] = 0u;                                    /* ASCII high byte */
        aDst[i + 1u] = (unsigned char)aStr[i / 2u];      /* low byte */
    }
}

/* Writes one format 0 name record: platform 3, encoding 1, language 0x0409. */
static void RZWriteNameRecord(unsigned char* aP, unsigned int aNameID,
                              unsigned int aLength, unsigned int aOffset)
{
    RZWriteBE16(aP + 0, 3u);          /* platform 3 (Windows) */
    RZWriteBE16(aP + 2, 1u);          /* encoding 1 (Unicode BMP) */
    RZWriteBE16(aP + 4, 0x0409u);     /* language 0x0409 (US English) */
    RZWriteBE16(aP + 6, aNameID);
    RZWriteBE16(aP + 8, aLength);     /* length in bytes of UTF-16BE string */
    RZWriteBE16(aP + 10, aOffset);    /* offset from string storage start */
}

/* Builds a minimal format 0 name table into aBuf. Returns the table length,
   or 0 when the table does not fit into aCap. */
static unsigned int RZBuildNameTable(const char* aFamily, size_t aFamLen,
                                     unsigned char* aBuf, unsigned int aCap)
{
    char s1[64];     /* name ID 1: family */
    char s3[80];     /* name ID 3: unique identifier */
    char s4[80];     /* name ID 4: full name */
    char s6[64];     /* name ID 6: PostScript name */
    unsigned int len1, len2, len3, len4, len6;
    unsigned int off1, off2, off3, off4, off6;
    unsigned int total;

    memcpy(s1, aFamily, aFamLen);                 /* aFamLen <= 63 checked by caller */
    s1[aFamLen] = 0;

    memcpy(s3, aFamily, aFamLen);                 /* aFamLen + 9 <= 80 checked by caller */
    s3[aFamLen] = ';';
    memcpy(s3 + aFamLen + 1u, "Regular", 7u);
    s3[aFamLen + 8u] = 0;

    memcpy(s4, aFamily, aFamLen);
    s4[aFamLen] = ' ';
    memcpy(s4 + aFamLen + 1u, "Regular", 7u);
    s4[aFamLen + 8u] = 0;

    RZMakePSName(aFamily, aFamLen, s6);           /* writes at most 63 chars + NUL */

    len1 = (unsigned int)aFamLen * 2u;            /* UTF-16BE: two bytes per ASCII char */
    len2 = 14u;                                   /* "Regular" */
    len3 = ((unsigned int)aFamLen + 8u) * 2u;     /* family + ";Regular" */
    len4 = len3;                                  /* family + " Regular" */
    len6 = (unsigned int)strlen(s6) * 2u;

    off1 = 0;
    off2 = off1 + len1;
    off3 = off2 + len2;
    off4 = off3 + len3;
    off6 = off4 + len4;
    total = 66u + off6 + len6;                    /* 6-byte header + 5*12 records + strings */

    if (total > aCap) return 0;                   /* check: generated table fits caller buffer */

    memset(aBuf, 0, total);
    RZWriteBE16(aBuf + 0, 0u);                    /* format 0 */
    RZWriteBE16(aBuf + 2, 5u);                    /* five name records */
    RZWriteBE16(aBuf + 4, 66u);                   /* string storage starts after records */

    RZWriteNameRecord(aBuf + 6u + 0u * 12u, 1u, len1, off1); /* family */
    RZWriteNameRecord(aBuf + 6u + 1u * 12u, 2u, len2, off2); /* "Regular" */
    RZWriteNameRecord(aBuf + 6u + 2u * 12u, 3u, len3, off3); /* unique identifier */
    RZWriteNameRecord(aBuf + 6u + 3u * 12u, 4u, len4, off4); /* full name */
    RZWriteNameRecord(aBuf + 6u + 4u * 12u, 6u, len6, off6); /* PostScript name */

    RZWriteUTF16BE(aBuf + 66u + off1, s1, len1);
    RZWriteUTF16BE(aBuf + 66u + off2, "Regular", len2);
    RZWriteUTF16BE(aBuf + 66u + off3, s3, len3);
    RZWriteUTF16BE(aBuf + 66u + off4, s4, len4);
    RZWriteUTF16BE(aBuf + 66u + off6, s6, len6);

    return total;
}

int RZRenameSFNT(const unsigned char* aData, size_t aLength, const char* aFamily,
                 unsigned char** aOut, size_t* aOutLength)
{
    unsigned int fileLen;
    unsigned int version;
    unsigned int numTables;
    unsigned int dirEnd;
    unsigned int outCount;
    unsigned int totalSize;
    unsigned int padded;
    unsigned int tag;
    unsigned int off;
    unsigned int len;
    unsigned int i;
    unsigned int hasHead;
    unsigned int hasMaxp;
    unsigned int hasCmap;
    unsigned int hasHhea;
    unsigned int hasName;
    unsigned int headIdx;
    unsigned int os2Idx;
    unsigned int pow2;
    unsigned int entrySelector;
    unsigned int searchRange;
    unsigned int rangeShift;
    unsigned int fileChecksum;
    size_t famLen;
    RZTableEntry* entries;
    unsigned char* out;
    unsigned char nameBuf[RZ_MAX_NAME];
    unsigned int nameLen;
    unsigned char familyChar;

    if (aOut == 0 || aOutLength == 0) return 0;   /* check: output pointers supplied */
    *aOut = 0;
    *aOutLength = 0;
    if (aData == 0 || aFamily == 0) return 0;     /* check: required inputs non-null */
    if (aLength < 12) return 0;                   /* check: full header present before reading it */
    if (aLength > (size_t)RZ_MAX_INPUT) return 0; /* check: input capped at 16 MB */
    fileLen = (unsigned int)aLength;              /* safe: aLength <= 16 MB */

    famLen = strlen(aFamily);                     /* aFamily is a caller-supplied C string */
    if (famLen == 0) return 0;                    /* check: family name not empty */
    if (famLen > 63) return 0;                    /* check: family short enough for uint16 offsets */
    for (i = 0; i < (unsigned int)famLen; i++) {
        familyChar = (unsigned char)aFamily[i];
        if (familyChar < 0x20u || familyChar > 0x7Eu) return 0; /* check: family is printable ASCII */
    }

    version = RZReadBE32(aData);                  /* safe: header bounds checked above */
    /* check: only plain sfnt versions; this also rejects 'ttcf' collections */
    if (version != RZ_VER_TRUETYPE && version != RZ_VER_OTTO && version != RZ_VER_TRUE)
        return 0;

    numTables = RZReadBE16(aData + 4);            /* safe: header bounds checked above */
    if (numTables == 0) return 0;                 /* check: directory not empty */
    if (numTables > RZ_MAX_TABLES) return 0;      /* check: count keeps sfnt header fields 16-bit */
    /* check: directory fits in the file (12 <= fileLen, numTables <= 4094: no overflow) */
    if (numTables > (fileLen - 12u) / 16u) return 0;
    dirEnd = 12u + numTables * 16u;               /* safe: cannot overflow */

    entries = (RZTableEntry*)malloc((numTables + 1u) * sizeof(RZTableEntry));
    if (entries == 0) return 0;                   /* check: allocation succeeded */

    hasHead = 0;
    hasMaxp = 0;
    hasCmap = 0;
    hasHhea = 0;
    hasName = 0;

    for (i = 0; i < numTables; i++) {
        const unsigned char* rec = aData + 12u + i * 16u; /* safe: dirEnd <= fileLen */
        tag = RZReadBE32(rec);                    /* safe: record inside directory */
        off = RZReadBE32(rec + 8);
        len = RZReadBE32(rec + 12);
        if (off > fileLen) { free(entries); return 0; }            /* check: offset inside file */
        if (len > fileLen - off) { free(entries); return 0; }      /* check: table end inside file, no overflow */
        if (len != 0 && off < dirEnd) { free(entries); return 0; } /* check: table does not overlap directory */
        entries[i].tag = tag;
        entries[i].offset = off;
        entries[i].length = len;
        entries[i].newOffset = 0;
        entries[i].checksum = 0;
        if (tag == RZ_TAG_HEAD) hasHead = 1;
        else if (tag == RZ_TAG_MAXP) hasMaxp = 1;
        else if (tag == RZ_TAG_CMAP) hasCmap = 1;
        else if (tag == RZ_TAG_HHEA) hasHhea = 1;
        else if (tag == RZ_TAG_NAME) hasName = 1;
    }

    if (!hasHead || !hasMaxp || !hasCmap || !hasHhea) { free(entries); return 0; } /* check: required tables present */

    qsort(entries, numTables, sizeof(RZTableEntry), RZCompareEntries); /* directory sorted by tag */

    for (i = 1; i < numTables; i++) {
        if (entries[i].tag == entries[i - 1u].tag) { free(entries); return 0; } /* check: no duplicate tags */
    }

    headIdx = RZ_NOT_FOUND;
    os2Idx = RZ_NOT_FOUND;
    for (i = 0; i < numTables; i++) {
        if (entries[i].tag == RZ_TAG_HEAD) headIdx = i;
        else if (entries[i].tag == RZ_TAG_OS2) os2Idx = i;
    }
    if (headIdx == RZ_NOT_FOUND) { free(entries); return 0; } /* check: head index located */
    if (entries[headIdx].length < 54u) { free(entries); return 0; } /* check: head holds all fixed fields */
    if (os2Idx != RZ_NOT_FOUND && entries[os2Idx].length < 64u) { free(entries); return 0; } /* check: OS/2 holds weight and fsSelection */

    nameLen = RZBuildNameTable(aFamily, famLen, nameBuf, RZ_MAX_NAME);
    if (nameLen == 0) { free(entries); return 0; } /* check: name table fits its buffer */

    if (hasName) {
        for (i = 0; i < numTables; i++) {
            if (entries[i].tag == RZ_TAG_NAME) {
                entries[i].offset = 0;            /* replaced: input name data is never read */
                entries[i].length = nameLen;
                entries[i].checksum = 0;
                break;
            }
        }
        outCount = numTables;
    } else {
        entries[numTables].tag = RZ_TAG_NAME;
        entries[numTables].offset = 0;
        entries[numTables].length = nameLen;
        entries[numTables].newOffset = 0;
        entries[numTables].checksum = 0;
        outCount = numTables + 1u;
        qsort(entries, outCount, sizeof(RZTableEntry), RZCompareEntries); /* keep directory sorted by tag */
        headIdx = RZ_NOT_FOUND;
        os2Idx = RZ_NOT_FOUND;
        for (i = 0; i < outCount; i++) {
            if (entries[i].tag == RZ_TAG_HEAD) headIdx = i;
            else if (entries[i].tag == RZ_TAG_OS2) os2Idx = i;
        }
        if (headIdx == RZ_NOT_FOUND) { free(entries); return 0; } /* check: head still located after sort */
    }

    totalSize = 12u + outCount * 16u;             /* header + directory; outCount <= 4095 */
    if (totalSize > RZ_MAX_OUTPUT) { free(entries); return 0; } /* check: output cap */
    for (i = 0; i < outCount; i++) {
        if (entries[i].length > 0xFFFFFFFCu) { free(entries); return 0; } /* check: length + padding cannot overflow */
        padded = (entries[i].length + 3u) & ~3u;  /* every table padded to 4 bytes */
        if (padded > RZ_MAX_OUTPUT - totalSize) { free(entries); return 0; } /* check: output cap, no overflow */
        entries[i].newOffset = totalSize;
        totalSize += padded;
    }

    out = (unsigned char*)malloc(totalSize);
    if (out == 0) { free(entries); return 0; }    /* check: allocation succeeded */
    memset(out, 0, totalSize);                    /* padding bytes stay zero */

    for (i = 0; i < outCount; i++) {
        unsigned char* dst = out + entries[i].newOffset;
        if (entries[i].tag == RZ_TAG_NAME) {
            memcpy(dst, nameBuf, nameLen);        /* nameLen <= padded output space */
        } else {
            memcpy(dst, aData + entries[i].offset, entries[i].length); /* bounds checked per entry above */
        }
        if (entries[i].tag == RZ_TAG_HEAD) {
            /* head length >= 54 checked; offset 8 = checkSumAdjustment, 44 = macStyle */
            RZWriteBE32(dst + 8, 0u);             /* zeroed while computing checksums */
            RZWriteBE16(dst + 44, 0u);            /* clear macStyle: plain regular face */
        } else if (entries[i].tag == RZ_TAG_OS2) {
            unsigned int fs;
            /* OS/2 length >= 64 checked; offset 4 = usWeightClass, 62 = fsSelection */
            RZWriteBE16(dst + 4, 400u);           /* regular weight for a plain GDI request */
            fs = RZReadBE16(dst + 62);
            fs = (fs & ~0x023Fu) | 0x0040u;       /* clear italic/bold/... bits, set REGULAR */
            RZWriteBE16(dst + 62, fs);
        }
        entries[i].checksum = RZChecksum(dst, entries[i].length);
    }

    RZWriteBE32(out + 0, version);                /* keep the original sfnt version */
    RZWriteBE16(out + 4, outCount);               /* new table count */
    pow2 = 1;
    entrySelector = 0;
    while (pow2 * 2u <= outCount) { pow2 *= 2u; entrySelector++; }
    searchRange = pow2 * 16u;
    rangeShift = outCount * 16u - searchRange;
    RZWriteBE16(out + 6, searchRange);
    RZWriteBE16(out + 8, entrySelector);
    RZWriteBE16(out + 10, rangeShift);

    for (i = 0; i < outCount; i++) {
        unsigned char* rec = out + 12u + i * 16u; /* directory bounds: i < outCount */
        RZWriteBE32(rec + 0, entries[i].tag);
        RZWriteBE32(rec + 4, entries[i].checksum);
        RZWriteBE32(rec + 8, entries[i].newOffset);
        RZWriteBE32(rec + 12, entries[i].length);
    }

    fileChecksum = RZChecksum(out, totalSize);    /* whole font with adjustment still zero */
    /* head checksum was computed with checkSumAdjustment = 0; patch it now */
    RZWriteBE32(out + entries[headIdx].newOffset + 8, 0xB1B0AFBAu - fileChecksum);

    *aOut = out;
    *aOutLength = (size_t)totalSize;
    free(entries);
    return 1;
}

