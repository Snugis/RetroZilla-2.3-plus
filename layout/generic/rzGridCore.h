#ifndef RZGRIDCORE_H
#define RZGRIDCORE_H

#define RZG_MAX_TRACKS 1024
#define RZG_MAX_AREAS 64
enum { RZG_FIXED, RZG_PERCENT, RZG_FR, RZG_AUTO, RZG_MINCONTENT, RZG_MAXCONTENT };
struct RZGridTrack { int minType; int minValue; int maxType; int maxValue; int autoFit; };
/* (percent is stored as value*1000, e.g. 25% is 25000; fr as value*1000) */
struct RZGridUnits { int px; int em; int rem; };   /* engine units per 1px, per 1em, per 1rem */
struct RZGridArea { char name[64]; int row, col, rowSpan, colSpan; };
struct RZGridItem { int col, colSpan, row, rowSpan; };   /* in: col/row 0-based or -1 for auto, spans >= 1; out: all resolved */
struct RZGridContribution { int start; int span; int minSize; int maxSize; };

int RZGridParseTracks(const char* aText, int aAvailable, int aGap, const RZGridUnits* aUnits, RZGridTrack* aOut, int aMax);
int RZGridParseAreas(const char* aText, RZGridArea* aOut, int aMax, int* aRows, int* aCols);
void RZGridParseLine(const char* aText, int aExplicit, int* aStart, int* aSpan);
void RZGridPlace(RZGridItem* aItems, int aCount, int aColumns, int aColumnFlow, int aDense, int* aOutCols, int* aOutRows);
void RZGridSizeTracks(const RZGridTrack* aTracks, int aCount, const RZGridContribution* aItems, int aItemCount, int aAvailable, int aGap, int aStretch, int* aOutSizes);

#endif
