#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include "rzGridCore.h"

#define RZG_SAT 0x3FFFFFFF

static int rzAddSat(int a, int b)
{
    if (a < 0) a = 0;
    if (b < 0) b = 0;
    if (a > RZG_SAT - b) return RZG_SAT;
    return a + b;
}

static int rzMulSat(int a, int b)
{
    if (a <= 0 || b <= 0) return 0;
    if (a > RZG_SAT / b) return RZG_SAT;
    return a * b;
}

/* computes floor(a*b/c) with saturation at RZG_SAT; 0 <= a < c, b >= 0 */
static int rzMulDivSmall(int a, int b, int c)
{
    int q, r, k;
    q = 0;
    r = 0;
    for (k = 30; k >= 0; k--) {
        if (q > (RZG_SAT / 2)) return RZG_SAT;
        q = q * 2;
        r = r * 2;
        if (r >= c) {
            r -= c;
            q++;
            if (q > RZG_SAT) return RZG_SAT;
        }
        if ((b >> k) & 1) {
            r += a;
            if (r >= c) {
                r -= c;
                q++;
                if (q > RZG_SAT) return RZG_SAT;
            }
        }
    }
    return q;
}

/* computes floor(a*b/c) with saturation, avoiding overflow; a,b >= 0, c > 0 */
static int rzMulDiv(int a, int b, int c)
{
    int q0, rem, hi, lo;
    if (c <= 0) return 0;
    if (a <= 0 || b <= 0) return 0;
    if (a > RZG_SAT) a = RZG_SAT;
    if (b > RZG_SAT) b = RZG_SAT;
    q0 = a / c;
    rem = a % c;
    hi = rzMulSat(q0, b);
    if (hi >= RZG_SAT) return RZG_SAT;
    lo = rzMulDivSmall(rem, b, c);
    return rzAddSat(hi, lo);
}

static int rzIsSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static int rzIsDigit(char c)
{
    return c >= '0' && c <= '9';
}

static int rzIsAlpha(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static char rzLower(char c)
{
    if (c >= 'A' && c <= 'Z') return (char)(c - 'A' + 'a');
    return c;
}

static int rzSkipWS(const char* s, int pos, int len)
{
    while (pos < len && rzIsSpace(s[pos])) pos++;
    return pos;
}

/* reads an identifier made of letters and '-' */
static int rzReadIdent(const char* s, int len, int pos, char* aBuf, int aBufSize, int* aAfter)
{
    int n;
    n = 0;
    while (pos < len && (rzIsAlpha(s[pos]) || s[pos] == '-')) {
        if (n < aBufSize - 1) aBuf[n] = rzLower(s[pos]);
        n++;
        pos++;
    }
    if (n == 0) return 0;
    if (n > aBufSize - 1) aBuf[aBufSize - 1] = 0;
    else aBuf[n] = 0;
    *aAfter = pos;
    return 1;
}

static int rzEqStr(const char* a, const char* b)
{
    while (*a != 0 && *b != 0) {
        if (*a != *b) return 0;
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}
/* parses a decimal number into thousandths (value*1000) */
static int rzParseNumber(const char* s, int len, int* pPos, int* aOut)
{
    int pos, sign, intPart, digits, frac, fracDigits, val;
    pos = *pPos;
    sign = 1;
    if (pos < len && (s[pos] == '+' || s[pos] == '-')) {
        if (s[pos] == '-') sign = -1;
        pos++;
    }
    intPart = 0;
    digits = 0;
    while (pos < len && rzIsDigit(s[pos])) {
        if (intPart < 100000) {
            intPart = intPart * 10 + (s[pos] - '0');
            if (intPart > 100000) intPart = 100000;
        }
        digits++;
        pos++;
    }
    frac = 0;
    fracDigits = 0;
    if (pos < len && s[pos] == '.' && pos + 1 < len && rzIsDigit(s[pos + 1])) {
        pos++;
        while (pos < len && rzIsDigit(s[pos])) {
            if (fracDigits < 3) {
                frac = frac * 10 + (s[pos] - '0');
                fracDigits++;
            }
            pos++;
        }
    }
    if (digits == 0 && fracDigits == 0) return 0;
    val = intPart * 1000;
    if (fracDigits == 1) val += frac * 100;
    else if (fracDigits == 2) val += frac * 10;
    else if (fracDigits == 3) val += frac;
    if (sign < 0) val = -val;
    *pPos = pos;
    *aOut = val;
    return 1;
}

static void rzReadUnit(const char* s, int len, int* pPos, char* aBuf, int aBufSize)
{
    int pos, n;
    pos = *pPos;
    n = 0;
    while (pos < len && rzIsAlpha(s[pos])) {
        if (n < aBufSize - 1) aBuf[n] = rzLower(s[pos]);
        n++;
        pos++;
    }
    if (pos < len && s[pos] == '%') {
        if (n < aBufSize - 1) aBuf[n] = '%';
        n++;
        pos++;
    }
    if (n > aBufSize - 1) aBuf[aBufSize - 1] = 0;
    else aBuf[n] = 0;
    *pPos = pos;
}

static int rzIsDelim(char c)
{
    return rzIsSpace(c) || c == ',' || c == ')' || c == '[' || c == ']';
}

static int rzParseSizeValue(const char* s, int len, int* pPos, const RZGridUnits* aUnits, int aAllowFr, int* aType, int* aValue)
{
    char ident[32];
    char unit[8];
    int pos, v, unitPos, type, val, after;
    pos = rzSkipWS(s, *pPos, len);
    if (pos >= len) return 0;
    if (rzIsAlpha(s[pos])) {
        if (!rzReadIdent(s, len, pos, ident, sizeof(ident), &after)) return 0;
        if (after < len && !rzIsDelim(s[after])) return 0;
        if (rzEqStr(ident, "auto")) { type = RZG_AUTO; val = 0; }
        else if (rzEqStr(ident, "min-content")) { type = RZG_MINCONTENT; val = 0; }
        else if (rzEqStr(ident, "max-content")) { type = RZG_MAXCONTENT; val = 0; }
        else return 0;
        *pPos = after;
        *aType = type;
        *aValue = val;
        return 1;
    }
    if (s[pos] == '+' || s[pos] == '-' || s[pos] == '.' || rzIsDigit(s[pos])) {
        if (!rzParseNumber(s, len, &pos, &v)) return 0;
        if (v < 0) return 0;
        unitPos = pos;
        rzReadUnit(s, len, &unitPos, unit, sizeof(unit));
        if (unitPos < len && !rzIsDelim(s[unitPos])) return 0;
        if (unit[0] == 0) {
            if (v != 0) return 0;
            type = RZG_FIXED;
            val = 0;
        } else if (rzEqStr(unit, "px")) {
            type = RZG_FIXED;
            val = rzMulDiv(v, aUnits->px, 1000);
        } else if (rzEqStr(unit, "em")) {
            type = RZG_FIXED;
            val = rzMulDiv(v, aUnits->em, 1000);
        } else if (rzEqStr(unit, "rem")) {
            type = RZG_FIXED;
            val = rzMulDiv(v, aUnits->rem, 1000);
        } else if (rzEqStr(unit, "%")) {
            type = RZG_PERCENT;
            val = v;
            if (val > 100000000) val = 100000000;
        } else if (rzEqStr(unit, "fr")) {
            if (!aAllowFr) return 0;
            type = RZG_FR;
            val = v;
            if (val > 1000000) val = 1000000;
        } else return 0;
        *pPos = unitPos;
        *aType = type;
        *aValue = val;
        return 1;
    }
    return 0;
}

static int rzIdentIsAt(const char* s, int len, int pos, const char* aWord, int* aAfter)
{
    char buf[32];
    int after;
    if (!rzReadIdent(s, len, pos, buf, sizeof(buf), &after)) return 0;
    if (!rzEqStr(buf, aWord)) return 0;
    *aAfter = after;
    return 1;
}
static int rzParseTrackAt(const char* s, int len, int* pPos, const RZGridUnits* aUnits, RZGridTrack* aOut)
{
    char ident[32];
    int pos, savePos, after, fnPos, t1, v1, t2, v2, p;
    pos = rzSkipWS(s, *pPos, len);
    if (pos >= len) return 0;
    savePos = pos;
    if (rzIsAlpha(s[pos]) || s[pos] == '-') {
        if (rzReadIdent(s, len, pos, ident, sizeof(ident), &after)) {
            fnPos = rzSkipWS(s, after, len);
            if (fnPos < len && s[fnPos] == '(') {
                if (rzEqStr(ident, "minmax")) {
                    p = fnPos + 1;
                    if (!rzParseSizeValue(s, len, &p, aUnits, 0, &t1, &v1)) return 0;
                    p = rzSkipWS(s, p, len);
                    if (p >= len || s[p] != ',') return 0;
                    p++;
                    if (!rzParseSizeValue(s, len, &p, aUnits, 1, &t2, &v2)) return 0;
                    p = rzSkipWS(s, p, len);
                    if (p >= len || s[p] != ')') return 0;
                    p++;
                    aOut->minType = t1;
                    aOut->minValue = v1;
                    aOut->maxType = t2;
                    aOut->maxValue = v2;
                    aOut->autoFit = 0;
                    *pPos = p;
                    return 1;
                }
                if (rzEqStr(ident, "fit-content")) {
                    p = fnPos + 1;
                    if (!rzParseSizeValue(s, len, &p, aUnits, 0, &t1, &v1)) return 0;
                    p = rzSkipWS(s, p, len);
                    if (p >= len || s[p] != ')') return 0;
                    p++;
                    aOut->minType = RZG_AUTO;
                    aOut->minValue = 0;
                    aOut->maxType = t1;
                    aOut->maxValue = v1;
                    aOut->autoFit = 0;
                    *pPos = p;
                    return 1;
                }
                return 0;
            }
        }
    }
    pos = savePos;
    if (!rzParseSizeValue(s, len, &pos, aUnits, 1, &t1, &v1)) return 0;
    if (t1 == RZG_FR) {
        aOut->minType = RZG_AUTO;
        aOut->minValue = 0;
        aOut->maxType = RZG_FR;
        aOut->maxValue = v1;
    } else {
        aOut->minType = t1;
        aOut->minValue = v1;
        aOut->maxType = t1;
        aOut->maxValue = v1;
    }
    aOut->autoFit = 0;
    *pPos = pos;
    return 1;
}

static int rzParseTrackList(const char* s, int aEndPos, int* pPos, const RZGridUnits* aUnits, RZGridTrack* aOut, int aMaxOut, int* aOutCount)
{
    int pos, count, close;
    pos = *pPos;
    count = 0;
    while (pos < aEndPos) {
        pos = rzSkipWS(s, pos, aEndPos);
        if (pos >= aEndPos) break;
        if (s[pos] == '[') {
            close = pos + 1;
            while (close < aEndPos && s[close] != ']') close++;
            if (close >= aEndPos) return 0;
            pos = close + 1;
            continue;
        }
        if (s[pos] == ']' || s[pos] == ')' || s[pos] == ',') return 0;
        if (count >= aMaxOut) return 0;
        if (!rzParseTrackAt(s, aEndPos, &pos, aUnits, &aOut[count])) return 0;
        count++;
    }
    *pPos = pos;
    *aOutCount = count;
    return 1;
}
int RZGridParseTracks(const char* aText, int aAvailable, int aGap, const RZGridUnits* aUnits, RZGridTrack* aOut, int aMax)
{
    RZGridUnits units;
    RZGridTrack temp[RZG_MAX_TRACKS];
    const char* s;
    int limit, gap, len, pos, count, after, p, reps, autoMode;
    int innerStart, closePos, k, e2, depth, innerPos, innerCount;
    int innerGap, repSize, tsz, repGap, denom, num, finalReps, maxReps, r, j, v;
    char ch;

    if (aText == 0 || aOut == 0 || aMax <= 0) return 0;
    limit = aMax;
    if (limit > RZG_MAX_TRACKS) limit = RZG_MAX_TRACKS;
    if (aUnits != 0) units = *aUnits;
    else {
        units.px = 0;
        units.em = 0;
        units.rem = 0;
    }
    gap = aGap;
    if (gap < 0) gap = 0;
    s = aText;
    len = (int)strlen(s);
    pos = 0;
    count = 0;
    while (pos < len) {
        pos = rzSkipWS(s, pos, len);
        if (pos >= len) break;
        if (s[pos] == '[') {
            k = pos + 1;
            while (k < len && s[k] != ']') k++;
            if (k >= len) return 0;
            pos = k + 1;
            continue;
        }
        if (s[pos] == ']' || s[pos] == ')' || s[pos] == ',') return 0;
        if (rzIdentIsAt(s, len, pos, "repeat", &after)) {
            p = rzSkipWS(s, after, len);
            if (p >= len || s[p] != '(') return 0;
            p++;
            p = rzSkipWS(s, p, len);
            reps = 0;
            autoMode = 0;
            if (rzIdentIsAt(s, len, p, "auto-fill", &after)) {
                autoMode = 1;
                p = after;
            } else if (rzIdentIsAt(s, len, p, "auto-fit", &after)) {
                autoMode = 2;
                p = after;
            } else {
                if (!rzParseNumber(s, len, &p, &v)) return 0;
                if (v < 1000 || (v % 1000) != 0) return 0;
                reps = v / 1000;
                if (reps < 1 || reps > RZG_MAX_TRACKS) return 0;
                if (p < len && !rzIsDelim(s[p])) return 0;
            }
            p = rzSkipWS(s, p, len);
            if (p >= len || s[p] != ',') return 0;
            p++;
            innerStart = p;
            depth = 1;
            closePos = -1;
            k = innerStart;
            while (k < len) {
                ch = s[k];
                if (ch == '[') {
                    e2 = k + 1;
                    while (e2 < len && s[e2] != ']') e2++;
                    if (e2 < len) {
                        k = e2 + 1;
                        continue;
                    }
                    k++;
                    continue;
                }
                if (ch == '(') depth++;
                else if (ch == ')') {
                    depth--;
                    if (depth == 0) {
                        closePos = k;
                        break;
                    }
                }
                k++;
            }
            if (closePos < 0) return 0;
            innerPos = innerStart;
            innerCount = 0;
            if (!rzParseTrackList(s, closePos, &innerPos, &units, temp, RZG_MAX_TRACKS, &innerCount)) return 0;
            if (innerPos != closePos) return 0;
            if (innerCount <= 0) return 0;
            if (innerCount > limit) return 0;
            finalReps = reps;
            if (autoMode != 0) {
                if (aAvailable < 0) {
                    finalReps = 1;
                } else {
                    repSize = 0;
                    for (j = 0; j < innerCount; j++) {
                        tsz = 0;
                        if (temp[j].minType == RZG_FIXED) tsz = temp[j].minValue;
                        else if (temp[j].minType == RZG_PERCENT) tsz = rzMulDiv(aAvailable, temp[j].minValue, 100000);
                        repSize = rzAddSat(repSize, tsz);
                    }
                    innerGap = innerCount - 1;
                    repGap = rzMulSat(gap, innerGap);
                    repSize = rzAddSat(repSize, repGap);
                    denom = rzAddSat(repSize, gap);
                    if (denom <= 0 || repSize <= 0) finalReps = 1;
                    else {
                        num = rzAddSat(aAvailable, gap);
                        finalReps = num / denom;
                        if (finalReps < 1) finalReps = 1;
                    }
                }
            }
            maxReps = (limit - count) / innerCount;
            if (maxReps <= 0) return 0;
            if (autoMode != 0) {
                if (finalReps > maxReps) finalReps = maxReps;
                if (finalReps < 1) finalReps = 1;
            } else {
                if (finalReps > maxReps) return 0;
            }
            for (r = 0; r < finalReps; r++) {
                for (j = 0; j < innerCount; j++) {
                    aOut[count] = temp[j];
                    aOut[count].autoFit = (autoMode == 2) ? 1 : 0;
                    count++;
                }
            }
            pos = closePos + 1;
            continue;
        }
        if (count >= limit) return 0;
        if (!rzParseTrackAt(s, len, &pos, &units, &aOut[count])) return 0;
        aOut[count].autoFit = 0;
        count++;
    }
    return count;
}
int RZGridParseAreas(const char* aText, RZGridArea* aOut, int aMax, int* aRows, int* aCols)
{
    int boxMinR[RZG_MAX_AREAS];
    int boxMaxR[RZG_MAX_AREAS];
    int boxMinC[RZG_MAX_AREAS];
    int boxMaxC[RZG_MAX_AREAS];
    int cellCount[RZG_MAX_AREAS];
    const char* s;
    char name[64];
    int limit, len, pos, rowCount, cols, areaCount, col;
    int tstart, tlen, k, allDots, idx, i, rs, cs;
    char q;

    if (aRows != 0) *aRows = 0;
    if (aCols != 0) *aCols = 0;
    if (aText == 0) return -1;
    if (aOut == 0) aMax = 0;
    limit = aMax;
    if (limit < 0) limit = 0;
    if (limit > RZG_MAX_AREAS) limit = RZG_MAX_AREAS;
    s = aText;
    len = (int)strlen(s);
    pos = 0;
    rowCount = 0;
    cols = -1;
    areaCount = 0;
    while (1) {
        pos = rzSkipWS(s, pos, len);
        if (pos >= len) break;
        q = s[pos];
        if (q != '"' && q != '\'') return -1;
        pos++;
        col = 0;
        while (pos < len && s[pos] != q) {
            while (pos < len && rzIsSpace(s[pos])) pos++;
            if (pos >= len || s[pos] == q) break;
            tstart = pos;
            while (pos < len && !rzIsSpace(s[pos]) && s[pos] != q) pos++;
            tlen = pos - tstart;
            if (tlen <= 0) return -1;
            if (col >= RZG_MAX_TRACKS) return -1;
            allDots = 1;
            for (k = 0; k < tlen; k++) {
                if (s[tstart + k] != '.') {
                    allDots = 0;
                    break;
                }
            }
            if (!allDots) {
                if (tlen > 63) return -1;
                for (k = 0; k < tlen; k++) name[k] = s[tstart + k];
                name[tlen] = 0;
                idx = -1;
                for (i = 0; i < areaCount; i++) {
                    if (strcmp(aOut[i].name, name) == 0) {
                        idx = i;
                        break;
                    }
                }
                if (idx < 0) {
                    if (areaCount >= limit) return -1;
                    idx = areaCount;
                    areaCount++;
                    strcpy(aOut[idx].name, name);
                    boxMinR[idx] = rowCount;
                    boxMaxR[idx] = rowCount;
                    boxMinC[idx] = col;
                    boxMaxC[idx] = col;
                    cellCount[idx] = 1;
                } else {
                    if (rowCount < boxMinR[idx]) boxMinR[idx] = rowCount;
                    if (rowCount > boxMaxR[idx]) boxMaxR[idx] = rowCount;
                    if (col < boxMinC[idx]) boxMinC[idx] = col;
                    if (col > boxMaxC[idx]) boxMaxC[idx] = col;
                    cellCount[idx]++;
                    if (cellCount[idx] > RZG_MAX_TRACKS * RZG_MAX_TRACKS) return -1;
                }
            }
            col++;
        }
        if (pos >= len) return -1;
        pos++;
        if (cols < 0) cols = col;
        else if (col != cols) return -1;
        rowCount++;
        if (rowCount > RZG_MAX_TRACKS) return -1;
    }
    for (i = 0; i < areaCount; i++) {
        rs = boxMaxR[i] - boxMinR[i] + 1;
        cs = boxMaxC[i] - boxMinC[i] + 1;
        if (rs <= 0 || cs <= 0) return -1;
        if (rs * cs != cellCount[i]) return -1;
        aOut[i].row = boxMinR[i];
        aOut[i].col = boxMinC[i];
        aOut[i].rowSpan = rs;
        aOut[i].colSpan = cs;
    }
    if (aRows != 0) *aRows = rowCount;
    if (aCols != 0) *aCols = (cols < 0) ? 0 : cols;
    return areaCount;
}
static int rzParseLinePart(const char* s, int aStart, int aEnd, int* aKind, int* aVal)
{
    char ident[32];
    int pos, after, v, n;
    pos = rzSkipWS(s, aStart, aEnd);
    if (pos >= aEnd) return 0;
    if (rzIsAlpha(s[pos])) {
        if (!rzReadIdent(s, aEnd, pos, ident, sizeof(ident), &after)) return 0;
        pos = rzSkipWS(s, after, aEnd);
        if (rzEqStr(ident, "auto")) {
            if (pos != aEnd) return 0;
            *aKind = 0;
            *aVal = 0;
            return 1;
        }
        if (rzEqStr(ident, "span")) {
            if (!rzParseNumber(s, aEnd, &pos, &v)) return 0;
            if (v < 1000 || (v % 1000) != 0) return 0;
            n = v / 1000;
            if (n < 1) return 0;
            if (n > RZG_MAX_TRACKS) n = RZG_MAX_TRACKS;
            pos = rzSkipWS(s, pos, aEnd);
            if (pos != aEnd) return 0;
            *aKind = 2;
            *aVal = n;
            return 1;
        }
        return 0;
    }
    if (s[pos] == '+' || s[pos] == '-' || s[pos] == '.' || rzIsDigit(s[pos])) {
        if (!rzParseNumber(s, aEnd, &pos, &v)) return 0;
        if (v == 0 || (v % 1000) != 0) return 0;
        n = v / 1000;
        if (n > 1000000) n = 1000000;
        if (n < -1000000) n = -1000000;
        if (n == 0) return 0;
        pos = rzSkipWS(s, pos, aEnd);
        if (pos != aEnd) return 0;
        *aKind = 1;
        *aVal = n;
        return 1;
    }
    return 0;
}

static int rzResolveLine(int aLine, int aExplicit)
{
    if (aLine > 0) return aLine - 1;
    if (aLine < 0) return aExplicit + aLine + 1;
    return 0;
}

static int rzClampLineIdx(int v)
{
    if (v < 0) return 0;
    if (v > RZG_MAX_TRACKS) return RZG_MAX_TRACKS;
    return v;
}

void RZGridParseLine(const char* aText, int aExplicit, int* aStart, int* aSpan)
{
    const char* s;
    int len, slash, i, ka, va, kb, vb, start, span, sLine, eLine, tmp;
    if (aStart != 0) *aStart = -1;
    if (aSpan != 0) *aSpan = 1;
    if (aText == 0) return;
    if (aExplicit < 0) aExplicit = 0;
    if (aExplicit > RZG_MAX_TRACKS) aExplicit = RZG_MAX_TRACKS;
    s = aText;
    len = (int)strlen(s);
    slash = -1;
    for (i = 0; i < len; i++) {
        if (s[i] == '/') {
            if (slash >= 0) return;
            slash = i;
        }
    }
    ka = 0;
    va = 0;
    kb = 0;
    vb = 0;
    if (slash < 0) {
        if (!rzParseLinePart(s, 0, len, &ka, &va)) return;
    } else {
        if (!rzParseLinePart(s, 0, slash, &ka, &va)) return;
        if (!rzParseLinePart(s, slash + 1, len, &kb, &vb)) return;
    }
    start = -1;
    span = 1;
    if (slash < 0) {
        if (ka == 0) {
            start = -1;
            span = 1;
        } else if (ka == 2) {
            start = -1;
            span = va;
        } else {
            start = rzClampLineIdx(rzResolveLine(va, aExplicit));
            if (start > RZG_MAX_TRACKS - 1) start = RZG_MAX_TRACKS - 1;
            span = 1;
        }
    } else {
        if (ka == 0) {
            if (kb == 0) {
                start = -1;
                span = 1;
            } else if (kb == 2) {
                start = -1;
                span = vb;
            } else {
                eLine = rzClampLineIdx(rzResolveLine(vb, aExplicit));
                start = eLine - 1;
                if (start < 0) start = 0;
                span = 1;
            }
        } else if (ka == 1) {
            sLine = rzClampLineIdx(rzResolveLine(va, aExplicit));
            if (kb == 0) {
                start = sLine;
                span = 1;
            } else if (kb == 2) {
                start = sLine;
                span = vb;
            } else {
                eLine = rzClampLineIdx(rzResolveLine(vb, aExplicit));
                if (sLine > eLine) {
                    tmp = sLine;
                    sLine = eLine;
                    eLine = tmp;
                }
                span = eLine - sLine;
                if (span < 1) span = 1;
                start = sLine;
            }
        } else {
            if (kb == 0) {
                start = -1;
                span = va;
            } else if (kb == 2) {
                start = -1;
                span = 1;
            } else {
                eLine = rzClampLineIdx(rzResolveLine(vb, aExplicit));
                start = eLine - va;
                if (start < 0) start = 0;
                span = va;
            }
        }
    }
    if (start >= 0) {
        if (start > RZG_MAX_TRACKS - 1) start = RZG_MAX_TRACKS - 1;
        if (span < 1) span = 1;
        if (span > RZG_MAX_TRACKS - start) span = RZG_MAX_TRACKS - start;
        if (span < 1) span = 1;
    } else {
        start = -1;
        if (span < 1) span = 1;
        if (span > RZG_MAX_TRACKS) span = RZG_MAX_TRACKS;
    }
    if (aStart != 0) *aStart = start;
    if (aSpan != 0) *aSpan = span;
}
#define RZG_OCC_WORDS (RZG_MAX_TRACKS / 32)

static int rzMinorStart(RZGridItem* aIt, int aSwap)
{
    return aSwap ? aIt->row : aIt->col;
}

static int rzMinorSpan(RZGridItem* aIt, int aSwap)
{
    return aSwap ? aIt->rowSpan : aIt->colSpan;
}

static int rzMajorStart(RZGridItem* aIt, int aSwap)
{
    return aSwap ? aIt->col : aIt->row;
}

static int rzMajorSpan(RZGridItem* aIt, int aSwap)
{
    return aSwap ? aIt->colSpan : aIt->rowSpan;
}

static void rzSetMinor(RZGridItem* aIt, int aSwap, int aStart, int aSpan)
{
    if (aSwap) {
        aIt->row = aStart;
        aIt->rowSpan = aSpan;
    } else {
        aIt->col = aStart;
        aIt->colSpan = aSpan;
    }
}

static void rzSetMajor(RZGridItem* aIt, int aSwap, int aStart, int aSpan)
{
    if (aSwap) {
        aIt->col = aStart;
        aIt->colSpan = aSpan;
    } else {
        aIt->row = aStart;
        aIt->rowSpan = aSpan;
    }
}

static unsigned int rzMaskBits(int aLo, int aHi)
{
    if (aLo <= 0 && aHi >= 31) return 0xFFFFFFFFu;
    return ((1u << (aHi - aLo + 1)) - 1u) << aLo;
}

static int rzRectFree(unsigned int aOcc[RZG_MAX_TRACKS][RZG_OCC_WORDS], int aRow, int aCol, int aRowSpan, int aColSpan)
{
    int rr, w, startW, endW, lo, hi, lastCol;
    unsigned int mask;
    lastCol = aCol + aColSpan - 1;
    startW = aCol >> 5;
    endW = lastCol >> 5;
    for (rr = aRow; rr < aRow + aRowSpan; rr++) {
        for (w = startW; w <= endW; w++) {
            lo = (w == startW) ? (aCol & 31) : 0;
            hi = (w == endW) ? (lastCol & 31) : 31;
            mask = rzMaskBits(lo, hi);
            if ((aOcc[rr][w] & mask) != 0) return 0;
        }
    }
    return 1;
}

static void rzRectFill(unsigned int aOcc[RZG_MAX_TRACKS][RZG_OCC_WORDS], int aRow, int aCol, int aRowSpan, int aColSpan)
{
    int rr, w, startW, endW, lo, hi, lastCol;
    unsigned int mask;
    lastCol = aCol + aColSpan - 1;
    startW = aCol >> 5;
    endW = lastCol >> 5;
    for (rr = aRow; rr < aRow + aRowSpan; rr++) {
        for (w = startW; w <= endW; w++) {
            lo = (w == startW) ? (aCol & 31) : 0;
            hi = (w == endW) ? (lastCol & 31) : 31;
            mask = rzMaskBits(lo, hi);
            aOcc[rr][w] |= mask;
        }
    }
}
void RZGridPlace(RZGridItem* aItems, int aCount, int aColumns, int aColumnFlow, int aDense, int* aOutCols, int* aOutRows)
{
    unsigned int (*occ)[RZG_OCC_WORDS];
    int swap, i, minorCount, cursorRow, cursorCol, maxAutoMinorSpan, maxMajorEnd;
    int minorStart, minorSpan, majorStart, majorSpan, c, r, col, cspan, maxR, maxC, found, endCol;
    if (aOutCols != 0) *aOutCols = 0;
    if (aOutRows != 0) *aOutRows = 0;
    if (aColumns < 1) aColumns = 1;
    if (aColumns > RZG_MAX_TRACKS) aColumns = RZG_MAX_TRACKS;
    if (aItems == 0 || aCount <= 0) {
        if (aColumnFlow != 0) {
            if (aOutRows != 0) *aOutRows = aColumns;
            if (aOutCols != 0) *aOutCols = 0;
        } else {
            if (aOutCols != 0) *aOutCols = aColumns;
            if (aOutRows != 0) *aOutRows = 0;
        }
        return;
    }
    /* too large for the stack */
    occ = (unsigned int (*)[RZG_OCC_WORDS])calloc(RZG_MAX_TRACKS, sizeof(*occ));
    if (occ == 0) return;
    /* dense packing looks from the start for every item */
    if (aCount > 2000) aDense = 0;
    swap = (aColumnFlow != 0) ? 1 : 0;
    for (i = 0; i < aCount; i++) {
        if (aItems[i].colSpan < 1) aItems[i].colSpan = 1;
        if (aItems[i].rowSpan < 1) aItems[i].rowSpan = 1;
        if (aItems[i].colSpan > RZG_MAX_TRACKS) aItems[i].colSpan = RZG_MAX_TRACKS;
        if (aItems[i].rowSpan > RZG_MAX_TRACKS) aItems[i].rowSpan = RZG_MAX_TRACKS;
        if (aItems[i].col < -1 || aItems[i].col >= RZG_MAX_TRACKS) {
            if (aItems[i].col < 0) aItems[i].col = -1;
            else aItems[i].col = RZG_MAX_TRACKS - 1;
        }
        if (aItems[i].row < -1 || aItems[i].row >= RZG_MAX_TRACKS) {
            if (aItems[i].row < 0) aItems[i].row = -1;
            else aItems[i].row = RZG_MAX_TRACKS - 1;
        }
    }
    /* pass 1: definite items */
    for (i = 0; i < aCount; i++) {
        minorStart = rzMinorStart(&aItems[i], swap);
        majorStart = rzMajorStart(&aItems[i], swap);
        if (minorStart >= 0 && majorStart >= 0) {
            minorSpan = rzMinorSpan(&aItems[i], swap);
            majorSpan = rzMajorSpan(&aItems[i], swap);
            if (minorStart > RZG_MAX_TRACKS - 1) minorStart = RZG_MAX_TRACKS - 1;
            if (majorStart > RZG_MAX_TRACKS - 1) majorStart = RZG_MAX_TRACKS - 1;
            if (minorSpan > RZG_MAX_TRACKS - minorStart) minorSpan = RZG_MAX_TRACKS - minorStart;
            if (majorSpan > RZG_MAX_TRACKS - majorStart) majorSpan = RZG_MAX_TRACKS - majorStart;
            rzSetMinor(&aItems[i], swap, minorStart, minorSpan);
            rzSetMajor(&aItems[i], swap, majorStart, majorSpan);
            rzRectFill(occ, majorStart, minorStart, majorSpan, minorSpan);
        }
    }
    /* pass 2: items locked to a major line */
    for (i = 0; i < aCount; i++) {
        majorStart = rzMajorStart(&aItems[i], swap);
        minorStart = rzMinorStart(&aItems[i], swap);
        if (majorStart >= 0 && minorStart < 0) {
            majorSpan = rzMajorSpan(&aItems[i], swap);
            minorSpan = rzMinorSpan(&aItems[i], swap);
            if (majorStart > RZG_MAX_TRACKS - 1) majorStart = RZG_MAX_TRACKS - 1;
            if (majorSpan > RZG_MAX_TRACKS - majorStart) majorSpan = RZG_MAX_TRACKS - majorStart;
            if (minorSpan > RZG_MAX_TRACKS) minorSpan = RZG_MAX_TRACKS;
            maxC = RZG_MAX_TRACKS - minorSpan;
            found = 0;
            c = 0;
            while (c <= maxC) {
                if (rzRectFree(occ, majorStart, c, majorSpan, minorSpan)) {
                    found = 1;
                    break;
                }
                c++;
            }
            if (!found) c = maxC;
            if (c < 0) c = 0;
            rzSetMinor(&aItems[i], swap, c, minorSpan);
            rzSetMajor(&aItems[i], swap, majorStart, majorSpan);
            rzRectFill(occ, majorStart, c, majorSpan, minorSpan);
        }
    }
    minorCount = aColumns;
    maxAutoMinorSpan = 0;
    for (i = 0; i < aCount; i++) {
        minorStart = rzMinorStart(&aItems[i], swap);
        minorSpan = rzMinorSpan(&aItems[i], swap);
        if (minorStart >= 0) {
            endCol = minorStart + minorSpan;
            if (endCol > minorCount) minorCount = endCol;
        } else {
            if (minorSpan > maxAutoMinorSpan) maxAutoMinorSpan = minorSpan;
        }
    }
    if (maxAutoMinorSpan > minorCount) minorCount = maxAutoMinorSpan;
    if (minorCount < 1) minorCount = 1;
    if (minorCount > RZG_MAX_TRACKS) minorCount = RZG_MAX_TRACKS;
    maxMajorEnd = 0;
    for (i = 0; i < aCount; i++) {
        majorStart = rzMajorStart(&aItems[i], swap);
        majorSpan = rzMajorSpan(&aItems[i], swap);
        if (majorStart >= 0) {
            endCol = majorStart + majorSpan;
            if (endCol > maxMajorEnd) maxMajorEnd = endCol;
        }
    }
    if (maxMajorEnd > RZG_MAX_TRACKS) maxMajorEnd = RZG_MAX_TRACKS;
    cursorRow = 0;
    cursorCol = 0;
    for (i = 0; i < aCount; i++) {
        majorStart = rzMajorStart(&aItems[i], swap);
        if (majorStart >= 0) continue;
        minorStart = rzMinorStart(&aItems[i], swap);
        minorSpan = rzMinorSpan(&aItems[i], swap);
        majorSpan = rzMajorSpan(&aItems[i], swap);
        if (minorSpan < 1) minorSpan = 1;
        if (minorSpan > RZG_MAX_TRACKS) minorSpan = RZG_MAX_TRACKS;
        if (majorSpan < 1) majorSpan = 1;
        if (majorSpan > RZG_MAX_TRACKS) majorSpan = RZG_MAX_TRACKS;
        if (aDense != 0) {
            cursorRow = 0;
            cursorCol = 0;
        }
        if (minorStart >= 0) {
            col = minorStart;
            if (col > RZG_MAX_TRACKS - 1) col = RZG_MAX_TRACKS - 1;
            cspan = minorSpan;
            if (col + cspan > minorCount) {
                if (col < minorCount) cspan = minorCount - col;
                else col = 0;
                if (cspan < 1) cspan = 1;
            }
            if (col + cspan > RZG_MAX_TRACKS) cspan = RZG_MAX_TRACKS - col;
            if (cspan < 1) cspan = 1;
            if (aDense == 0) {
                if (col < cursorCol) cursorRow++;
                cursorCol = col;
            } else {
                cursorCol = col;
            }
            if (cursorRow < 0) cursorRow = 0;
            r = cursorRow;
            maxR = RZG_MAX_TRACKS - majorSpan;
            if (maxR < 0) maxR = 0;
            while (r <= maxR && !rzRectFree(occ, r, col, majorSpan, cspan)) r++;
            if (r > maxR) r = maxR;
            rzSetMinor(&aItems[i], swap, col, cspan);
            rzSetMajor(&aItems[i], swap, r, majorSpan);
            rzRectFill(occ, r, col, majorSpan, cspan);
            cursorRow = r;
            cursorCol = col;
            if (r + majorSpan > maxMajorEnd) maxMajorEnd = r + majorSpan;
        } else {
            cspan = minorSpan;
            if (cspan > minorCount) cspan = minorCount;
            if (cspan < 1) cspan = 1;
            r = cursorRow;
            if (r < 0) r = 0;
            col = cursorCol;
            if (col < 0) col = 0;
            maxR = RZG_MAX_TRACKS - majorSpan;
            if (maxR < 0) maxR = 0;
            found = 0;
            while (r <= maxR) {
                if (col + cspan > minorCount) {
                    r++;
                    col = 0;
                    continue;
                }
                if (rzRectFree(occ, r, col, majorSpan, cspan)) {
                    found = 1;
                    break;
                }
                col++;
            }
            if (!found) {
                r = maxR;
                col = 0;
            }
            if (col < 0) col = 0;
            if (col + cspan > minorCount) {
                col = 0;
                if (cspan > minorCount) cspan = minorCount;
            }
            if (col + cspan > RZG_MAX_TRACKS) cspan = RZG_MAX_TRACKS - col;
            if (cspan < 1) cspan = 1;
            rzSetMinor(&aItems[i], swap, col, cspan);
            rzSetMajor(&aItems[i], swap, r, majorSpan);
            rzRectFill(occ, r, col, majorSpan, cspan);
            cursorRow = r;
            cursorCol = col;
            if (r + majorSpan > maxMajorEnd) maxMajorEnd = r + majorSpan;
        }
        if (maxMajorEnd > RZG_MAX_TRACKS) maxMajorEnd = RZG_MAX_TRACKS;
    }
    if (maxMajorEnd < 0) maxMajorEnd = 0;
    if (maxMajorEnd > RZG_MAX_TRACKS) maxMajorEnd = RZG_MAX_TRACKS;
    free(occ);
    if (swap) {
        if (aOutRows != 0) *aOutRows = minorCount;
        if (aOutCols != 0) *aOutCols = maxMajorEnd;
    } else {
        if (aOutCols != 0) *aOutCols = minorCount;
        if (aOutRows != 0) *aOutRows = maxMajorEnd;
    }
}
static int rzTypeMatch(int type, int filter)
{
    if (filter == 0) return type == RZG_AUTO || type == RZG_MINCONTENT;
    if (filter == 1) return type == RZG_MAXCONTENT;
    if (filter == 2) return type == RZG_AUTO || type == RZG_MAXCONTENT;
    return type == RZG_MINCONTENT;
}

static void rzGrowRange(int* aSize, int s, int e, int aTarget, int aGapTotal, const int* aCollapsed, const int* aType, int aFilter)
{
    int i, sum, extra, cnt, share, rem, add;
    sum = aGapTotal;
    for (i = s; i < e; i++) {
        if (!aCollapsed[i]) sum = rzAddSat(sum, aSize[i]);
    }
    if (sum >= aTarget) return;
    extra = aTarget - sum;
    cnt = 0;
    for (i = s; i < e; i++) {
        if (!aCollapsed[i] && rzTypeMatch(aType[i], aFilter)) cnt++;
    }
    if (cnt <= 0) return;
    share = extra / cnt;
    rem = extra % cnt;
    for (i = s; i < e; i++) {
        if (!aCollapsed[i] && rzTypeMatch(aType[i], aFilter)) {
            add = share;
            if (rem > 0) {
                add++;
                rem--;
            }
            aSize[i] = rzAddSat(aSize[i], add);
        }
    }
}

void RZGridSizeTracks(const RZGridTrack* aTracks, int aCount, const RZGridContribution* aItems, int aItemCount, int aAvailable, int aGap, int aStretch, int* aOutSizes)
{
    int base[RZG_MAX_TRACKS];
    int limit[RZG_MAX_TRACKS];
    int collapsed[RZG_MAX_TRACKS];
    int hasItem[RZG_MAX_TRACKS];
    int eMin[RZG_MAX_TRACKS];
    int eMax[RZG_MAX_TRACKS];
    int isFlex[RZG_MAX_TRACKS];
    int frVal[RZG_MAX_TRACKS];
    int i, k, avail, gap, s, e, n;
    int mn, mx, mnv, mxv, b, lim;
    int cmin, cmax, gapTotal, activeCount, gapAll, sumBase, used, freeSpace;
    int remaining, growCount, share, frozenAny, cap, add, iter;
    int sumNonFlexBase, spaceToFill, sumFactor, flexLeft, leftover, frSize, shareSize, changed;
    const RZGridTrack* t;
    if (aOutSizes == 0) return;
    if (aTracks == 0 || aCount <= 0) return;
    if (aCount > RZG_MAX_TRACKS) aCount = RZG_MAX_TRACKS;
    if (aItemCount < 0) aItemCount = 0;
    gap = aGap;
    if (gap < 0) gap = 0;
    avail = aAvailable;
    if (avail >= 0 && avail > RZG_SAT) avail = RZG_SAT;
    if (avail < 0) avail = -1;
    for (i = 0; i < aCount; i++) hasItem[i] = 0;
    if (aItems != 0) {
        for (k = 0; k < aItemCount; k++) {
            s = aItems[k].start;
            n = aItems[k].span;
            if (s < 0 || s >= aCount || n <= 0) continue;
            if (n > aCount - s) n = aCount - s;
            for (i = s; i < s + n; i++) hasItem[i] = 1;
        }
    }
    for (i = 0; i < aCount; i++) {
        t = &aTracks[i];
        collapsed[i] = 0;
        isFlex[i] = 0;
        frVal[i] = 0;
        eMin[i] = t->minType;
        eMax[i] = t->maxType;
        if (t->autoFit && !hasItem[i]) {
            collapsed[i] = 1;
            base[i] = 0;
            limit[i] = 0;
            eMin[i] = RZG_AUTO;
            eMax[i] = RZG_AUTO;
            continue;
        }
        mn = t->minType;
        mx = t->maxType;
        mnv = t->minValue;
        mxv = t->maxValue;
        if (mnv < 0) mnv = 0;
        if (mxv < 0) mxv = 0;
        if (mnv > RZG_SAT) mnv = RZG_SAT;
        if (mxv > RZG_SAT) mxv = RZG_SAT;
        if (avail < 0) {
            if (mn == RZG_PERCENT) {
                mn = RZG_AUTO;
                mnv = 0;
            }
            if (mx == RZG_PERCENT) {
                mx = RZG_AUTO;
                mxv = 0;
            }
            if (mx == RZG_FR) {
                mx = RZG_MAXCONTENT;
                mxv = 0;
            }
        }
        eMin[i] = mn;
        eMax[i] = mx;
        b = 0;
        if (mn == RZG_FIXED) b = mnv;
        else if (mn == RZG_PERCENT) b = rzMulDiv(avail, mnv, 100000);
        if (b > RZG_SAT) b = RZG_SAT;
        base[i] = b;
        lim = 0;
        if (mx == RZG_FIXED) lim = mxv;
        else if (mx == RZG_PERCENT) lim = rzMulDiv(avail, mxv, 100000);
        if (lim > RZG_SAT) lim = RZG_SAT;
        limit[i] = lim;
        if (mx == RZG_FR) {
            isFlex[i] = 1;
            frVal[i] = mxv;
            if (frVal[i] > 1000000) frVal[i] = 1000000;
        }
    }
    if (aItems != 0) {
        for (k = 0; k < aItemCount; k++) {
            if (aItems[k].span != 1) continue;
            s = aItems[k].start;
            if (s < 0 || s >= aCount) continue;
            if (collapsed[s]) continue;
            cmin = aItems[k].minSize;
            cmax = aItems[k].maxSize;
            if (cmin < 0) cmin = 0;
            if (cmax < cmin) cmax = cmin;
            if (cmin > RZG_SAT) cmin = RZG_SAT;
            if (cmax > RZG_SAT) cmax = RZG_SAT;
            mn = eMin[s];
            mx = eMax[s];
            if (mn == RZG_AUTO || mn == RZG_MINCONTENT) {
                if (base[s] < cmin) base[s] = cmin;
            } else if (mn == RZG_MAXCONTENT) {
                if (base[s] < cmax) base[s] = cmax;
            }
            if (mx == RZG_AUTO || mx == RZG_MAXCONTENT) {
                if (limit[s] < cmax) limit[s] = cmax;
            } else if (mx == RZG_MINCONTENT) {
                if (limit[s] < cmin) limit[s] = cmin;
            }
        }
        for (k = 0; k < aItemCount; k++) {
            if (aItems[k].span <= 1) continue;
            s = aItems[k].start;
            n = aItems[k].span;
            if (s < 0 || s >= aCount) continue;
            if (n > aCount - s) n = aCount - s;
            e = s + n;
            if (e <= s) continue;
            cmin = aItems[k].minSize;
            cmax = aItems[k].maxSize;
            if (cmin < 0) cmin = 0;
            if (cmax < cmin) cmax = cmin;
            if (cmin > RZG_SAT) cmin = RZG_SAT;
            if (cmax > RZG_SAT) cmax = RZG_SAT;
            gapTotal = rzMulSat(gap, n - 1);
            rzGrowRange(base, s, e, cmin, gapTotal, collapsed, eMin, 0);
            rzGrowRange(base, s, e, cmax, gapTotal, collapsed, eMin, 1);
            rzGrowRange(limit, s, e, cmax, gapTotal, collapsed, eMax, 2);
            rzGrowRange(limit, s, e, cmin, gapTotal, collapsed, eMax, 3);
        }
    }
    for (i = 0; i < aCount; i++) {
        if (collapsed[i]) {
            base[i] = 0;
            limit[i] = 0;
            continue;
        }
        if (isFlex[i]) limit[i] = base[i];
        else if (limit[i] < base[i]) limit[i] = base[i];
        if (base[i] > RZG_SAT) base[i] = RZG_SAT;
        if (limit[i] > RZG_SAT) limit[i] = RZG_SAT;
    }
    activeCount = 0;
    for (i = 0; i < aCount; i++) {
        if (!collapsed[i]) activeCount++;
    }
    gapAll = (activeCount > 1) ? rzMulSat(gap, activeCount - 1) : 0;
    if (avail < 0) {
        for (i = 0; i < aCount; i++) {
            if (collapsed[i]) {
                aOutSizes[i] = 0;
                continue;
            }
            if (base[i] < limit[i]) base[i] = limit[i];
            aOutSizes[i] = base[i];
        }
        return;
    }
    sumBase = 0;
    for (i = 0; i < aCount; i++) {
        if (!collapsed[i]) sumBase = rzAddSat(sumBase, base[i]);
    }
    used = rzAddSat(gapAll, sumBase);
    freeSpace = (avail > used) ? (avail - used) : 0;
    if (freeSpace > 0) {
        remaining = freeSpace;
        for (iter = 0; iter <= aCount; iter++) {
            if (remaining <= 0) break;
            growCount = 0;
            for (i = 0; i < aCount; i++) {
                if (!collapsed[i] && !isFlex[i] && base[i] < limit[i]) growCount++;
            }
            if (growCount == 0) break;
            share = remaining / growCount;
            if (share == 0) {
                for (i = 0; i < aCount && remaining > 0; i++) {
                    if (!collapsed[i] && !isFlex[i] && base[i] < limit[i]) {
                        base[i] = rzAddSat(base[i], 1);
                        remaining--;
                    }
                }
                break;
            }
            frozenAny = 0;
            for (i = 0; i < aCount; i++) {
                if (collapsed[i] || isFlex[i] || base[i] >= limit[i]) continue;
                cap = limit[i] - base[i];
                add = (share < cap) ? share : cap;
                base[i] = rzAddSat(base[i], add);
                remaining -= add;
                if (add < share) frozenAny = 1;
                if (remaining <= 0) {
                    remaining = 0;
                    break;
                }
            }
            if (remaining <= 0) break;
            if (!frozenAny) {
                for (i = 0; i < aCount && remaining > 0; i++) {
                    if (!collapsed[i] && !isFlex[i] && base[i] < limit[i]) {
                        base[i] = rzAddSat(base[i], 1);
                        remaining--;
                    }
                }
                break;
            }
        }
    }
    flexLeft = 0;
    for (i = 0; i < aCount; i++) {
        if (collapsed[i]) {
            isFlex[i] = 0;
            continue;
        }
        if (isFlex[i]) flexLeft++;
    }
    if (flexLeft > 0) {
        sumNonFlexBase = 0;
        for (i = 0; i < aCount; i++) {
            if (!collapsed[i] && !isFlex[i]) sumNonFlexBase = rzAddSat(sumNonFlexBase, base[i]);
        }
        spaceToFill = (avail > gapAll) ? (avail - gapAll) : 0;
        for (iter = 0; iter <= aCount; iter++) {
            flexLeft = 0;
            sumFactor = 0;
            for (i = 0; i < aCount; i++) {
                if (isFlex[i]) {
                    flexLeft++;
                    sumFactor += frVal[i];
                    if (sumFactor > RZG_SAT) sumFactor = RZG_SAT;
                }
            }
            if (flexLeft == 0) break;
            if (sumFactor < 1000) sumFactor = 1000;
            leftover = (spaceToFill > sumNonFlexBase) ? (spaceToFill - sumNonFlexBase) : 0;
            frSize = rzMulDiv(leftover, 1000, sumFactor);
            changed = 0;
            for (i = 0; i < aCount; i++) {
                if (!isFlex[i]) continue;
                shareSize = rzMulDiv(frSize, frVal[i], 1000);
                if (shareSize < base[i]) {
                    isFlex[i] = 0;
                    sumNonFlexBase = rzAddSat(sumNonFlexBase, base[i]);
                    changed = 1;
                }
            }
            if (!changed) {
                for (i = 0; i < aCount; i++) {
                    if (isFlex[i]) {
                        shareSize = rzMulDiv(frSize, frVal[i], 1000);
                        if (shareSize > base[i]) base[i] = shareSize;
                    }
                }
                break;
            }
        }
    }
    if (aStretch != 0) {
        sumBase = 0;
        for (i = 0; i < aCount; i++) {
            if (!collapsed[i]) sumBase = rzAddSat(sumBase, base[i]);
        }
        used = rzAddSat(gapAll, sumBase);
        freeSpace = (avail > used) ? (avail - used) : 0;
        if (freeSpace > 0) {
            growCount = 0;
            for (i = 0; i < aCount; i++) {
                if (!collapsed[i] && eMax[i] == RZG_AUTO) growCount++;
            }
            if (growCount > 0) {
                share = freeSpace / growCount;
                remaining = freeSpace % growCount;
                for (i = 0; i < aCount; i++) {
                    if (!collapsed[i] && eMax[i] == RZG_AUTO) {
                        add = share;
                        if (remaining > 0) {
                            add++;
                            remaining--;
                        }
                        base[i] = rzAddSat(base[i], add);
                    }
                }
            }
        }
    }
    for (i = 0; i < aCount; i++) {
        aOutSizes[i] = collapsed[i] ? 0 : base[i];
    }
}
