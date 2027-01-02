/* -*- Mode: C++; tab-width: 2; indent-tabs-mode: nil; c-basic-offset: 2 -*- */
/*
 * RetroZilla: the frame of a "display: flex" element.
 *
 * It is a block frame with its own line layout: every flex item is a block
 * (nsStyleContext blockifies the children, nsCSSFrameConstructor wraps text
 * into anonymous blocks), so each item has a line of its own, and Reflow()
 * only sizes and places those.  Painting, event handling, absolutely
 * positioned children and dynamic changes are the block frame's.
 *
 * The flex properties are kept in the box properties of the style system:
 * flex-direction / flex-wrap in box-orient, flex-grow in box-flex,
 * justify-content in box-pack, align-items in box-align, order in
 * box-ordinal-group.  Items shrink with flex-shrink 1, not below their
 * minimum content width.
 */

#include "nsCOMPtr.h"
#include "nsBlockFrame.h"
#include "nsHTMLParts.h"
#include "nsHTMLContainerFrame.h"
#include "nsHTMLReflowState.h"
#include "nsHTMLReflowMetrics.h"
#include "nsPresContext.h"
#include "nsIPresShell.h"
#include "nsStyleContext.h"
#include "nsStyleConsts.h"
#include "nsLayoutAtoms.h"
#include "nsReflowPath.h"
#include "nsVoidArray.h"
#include "nsQuickSort.h"
#include "nsSpaceManager.h"
#include "rzGridCore.h"

// The min-content and max-content border-box widths of an item
struct RZIntrinsic {
  nsIFrame* frame;
  nscoord min;
  nscoord max;
};

struct RZFlexItem {
  nsIFrame* frame;
  nsLineBox* line;
  PRInt32 order;
  nsReflowReason reason;
  PRBool onPath;        // target of the incremental reflow
  PRBool reflowed;

  nsMargin margin;      // auto margins are 0 until free space is handed out
  PRBool autoLeft, autoRight, autoTop, autoBottom;
  nsMargin bp;
  PRBool hasWidth;      // CSS width is not auto
  PRBool hasHeight;
  PRBool replaced;
  nscoord cssWidth;     // border-box, valid if hasWidth
  nscoord minWidth, maxWidth;    // border-box
  nscoord minHeight, maxHeight;  // border-box

  float grow;
  float shrink;
  PRUint8 align;        // align-self, or the container's align-items
  nscoord base;         // flex base size (border-box, main axis)
  nscoord basis;        // flex-basis as a border-box size, -1 if auto
  nscoord floor;        // smallest size shrinking may give
  nscoord size;         // used main size
  PRBool frozen;

  nsSize used;          // size after the last reflow
  nsPoint pos;
  nsRect overflow;

  nscoord MarginWidth() const { return margin.left + margin.right; }
  nscoord MarginHeight() const { return margin.top + margin.bottom; }
};

class nsFlexFrame : public nsBlockFrame {
public:
  nsFlexFrame() {
    // neither floats nor margins pass through a flex container
    SetFlags(NS_BLOCK_SPACE_MGR | NS_BLOCK_MARGIN_ROOT);
  }
  virtual ~nsFlexFrame();

  NS_IMETHOD Reflow(nsPresContext*          aPresContext,
                    nsHTMLReflowMetrics&     aMetrics,
                    const nsHTMLReflowState& aReflowState,
                    nsReflowStatus&          aStatus);

private:
  void InitItem(nsPresContext* aPresContext, const nsHTMLReflowState& aState,
                RZFlexItem& aItem, nscoord aContentWidth);
  // Reflows an item.  aWidth / aHeight are border-box sizes, or
  // NS_UNCONSTRAINEDSIZE to leave that dimension to the item.
  void ReflowItem(nsPresContext* aPresContext, const nsHTMLReflowState& aState,
                  RZFlexItem& aItem, nscoord aAvailWidth, nscoord aWidth,
                  nscoord aHeight, nscoord* aMinWidth);
  RZIntrinsic* Measure(nsPresContext* aPresContext,
                       const nsHTMLReflowState& aState, RZFlexItem& aItem);
  void ForgetIntrinsic(nsIFrame* aFrame);
  // display: grid
  void LayoutGrid(nsPresContext* aPresContext,
                  const nsHTMLReflowState& aState, RZFlexItem** aItems,
                  PRInt32 aCount, nscoord aWidth, nscoord aHeight,
                  const nsMargin& aBorderPadding, nscoord& aContentWidth,
                  nscoord& aContentHeight, nscoord& aMinContentWidth);

  nsVoidArray mIntrinsics;  // of RZIntrinsic*
};

nsresult
NS_NewFlexFrame(nsIPresShell* aPresShell, nsIFrame** aNewFrame)
{
  NS_ENSURE_ARG_POINTER(aNewFrame);
  nsFlexFrame* it = new (aPresShell) nsFlexFrame;
  if (!it)
    return NS_ERROR_OUT_OF_MEMORY;
  *aNewFrame = it;
  return NS_OK;
}

nsFlexFrame::~nsFlexFrame()
{
  for (PRInt32 i = 0; i < mIntrinsics.Count(); ++i)
    delete NS_STATIC_CAST(RZIntrinsic*, mIntrinsics.ElementAt(i));
}

void
nsFlexFrame::ForgetIntrinsic(nsIFrame* aFrame)
{
  for (PRInt32 i = mIntrinsics.Count() - 1; i >= 0; --i) {
    RZIntrinsic* entry = NS_STATIC_CAST(RZIntrinsic*, mIntrinsics.ElementAt(i));
    if (entry->frame == aFrame) {
      delete entry;
      mIntrinsics.RemoveElementAt(i);
    }
  }
}

static nscoord RZAdd(nscoord aValue, nscoord aExtra)
{
  return aValue == NS_UNCONSTRAINEDSIZE ? aValue : aValue + aExtra;
}

static nscoord RZClamp(nscoord aValue, nscoord aMin, nscoord aMax)
{
  if (aMax != NS_UNCONSTRAINEDSIZE && aValue > aMax)
    aValue = aMax;
  return PR_MAX(aValue, aMin);
}

static nscoord RZMargin(const nsStyleCoord& aCoord, nscoord aWidth)
{
  if (aCoord.GetUnit() == eStyleUnit_Coord)
    return aCoord.GetCoordValue();
  if (aCoord.GetUnit() == eStyleUnit_Percent &&
      aWidth != NS_UNCONSTRAINEDSIZE)
    return NSToCoordRound(aCoord.GetPercentValue() * aWidth);
  return 0;
}

void
nsFlexFrame::InitItem(nsPresContext* aPresContext,
                      const nsHTMLReflowState& aState,
                      RZFlexItem& aItem, nscoord aContentWidth)
{
  nsSize avail(aContentWidth, NS_UNCONSTRAINEDSIZE);
  nsHTMLReflowState state(aPresContext, aState, aItem.frame, avail,
                          eReflowReason_Resize);

  const nsStylePosition* position = aItem.frame->GetStylePosition();
  const nsStyleMargin* margin = aItem.frame->GetStyleMargin();
  aItem.autoLeft = margin->mMargin.GetLeftUnit() == eStyleUnit_Auto;
  aItem.autoRight = margin->mMargin.GetRightUnit() == eStyleUnit_Auto;
  aItem.autoTop = margin->mMargin.GetTopUnit() == eStyleUnit_Auto;
  aItem.autoBottom = margin->mMargin.GetBottomUnit() == eStyleUnit_Auto;
  // Not state.mComputedMargin: for a block of a given width that puts the
  // remaining space into margin-right.
  nsStyleCoord coord;
  aItem.margin.left = RZMargin(margin->mMargin.GetLeft(coord), aContentWidth);
  aItem.margin.right = RZMargin(margin->mMargin.GetRight(coord), aContentWidth);
  aItem.margin.top = RZMargin(margin->mMargin.GetTop(coord), aContentWidth);
  aItem.margin.bottom =
    RZMargin(margin->mMargin.GetBottom(coord), aContentWidth);
  aItem.bp = state.mComputedBorderPadding;

  nsStyleUnit widthUnit = position->mWidth.GetUnit();
  nsStyleUnit heightUnit = position->mHeight.GetUnit();
  aItem.replaced = NS_FRAME_IS_REPLACED(state.mFrameType);
  aItem.hasWidth = widthUnit != eStyleUnit_Auto &&
    !(RZIsPercentUnit(widthUnit) &&
      aContentWidth == NS_UNCONSTRAINEDSIZE) &&
    state.mComputedWidth != NS_UNCONSTRAINEDSIZE;
  aItem.hasHeight = heightUnit != eStyleUnit_Auto &&
    state.mComputedHeight != NS_UNCONSTRAINEDSIZE;
  nscoord horizontal = aItem.bp.left + aItem.bp.right;
  nscoord vertical = aItem.bp.top + aItem.bp.bottom;
  aItem.cssWidth = aItem.hasWidth ? state.mComputedWidth + horizontal : 0;
  aItem.minWidth = position->mMinWidthSet
    ? state.mComputedMinWidth + horizontal : -1;  // -1: automatic
  aItem.maxWidth = RZAdd(state.mComputedMaxWidth, horizontal);
  aItem.minHeight = state.mComputedMinHeight > 0
    ? state.mComputedMinHeight + vertical : 0;
  aItem.maxHeight = RZAdd(state.mComputedMaxHeight, vertical);
}

void
nsFlexFrame::ReflowItem(nsPresContext* aPresContext,
                        const nsHTMLReflowState& aState, RZFlexItem& aItem,
                        nscoord aAvailWidth, nscoord aWidth, nscoord aHeight,
                        nscoord* aMinWidth)
{
  nsSize avail(RZAdd(aAvailWidth, 0), NS_UNCONSTRAINEDSIZE);
  PRBool first = !aItem.reflowed;
  // An incremental reflow is handed to the item once, by the first reflow.
  PRBool incremental = first && aItem.onPath &&
                       !(aItem.frame->GetStateBits() & NS_FRAME_FIRST_REFLOW);
  nsReflowReason reason = first ? aItem.reason : eReflowReason_Resize;

  nsHTMLReflowState* state = incremental
    ? new nsHTMLReflowState(aPresContext, aState, aItem.frame, avail)
    : new nsHTMLReflowState(aPresContext, aState, aItem.frame, avail, reason);
  if (!state)
    return;

  if (aWidth == NS_UNCONSTRAINEDSIZE) {
    // Measuring looks at the content, also of a box with a width of its own:
    // that bounds how far such an item shrinks.
    if (aMinWidth && !aItem.replaced)
      state->mComputedWidth = NS_UNCONSTRAINEDSIZE;
  }
  else {
    state->mComputedWidth =
      PR_MAX(0, aWidth - aItem.bp.left - aItem.bp.right);
  }
  if (aHeight != NS_UNCONSTRAINEDSIZE) {
    state->mComputedHeight =
      PR_MAX(0, aHeight - aItem.bp.top - aItem.bp.bottom);
  }

  nsHTMLReflowMetrics metrics(aMinWidth != nsnull);
  nsReflowStatus status = NS_FRAME_COMPLETE;
  ReflowChild(aItem.frame, aPresContext, metrics, *state,
              aItem.pos.x, aItem.pos.y, NS_FRAME_NO_MOVE_FRAME, status);
  FinishReflowChild(aItem.frame, aPresContext, state, metrics,
                    aItem.pos.x, aItem.pos.y, NS_FRAME_NO_MOVE_FRAME);
  delete state;

  aItem.reflowed = PR_TRUE;
  aItem.used.SizeTo(metrics.width, metrics.height);
  aItem.overflow = (aItem.frame->GetStateBits() & NS_FRAME_OUTSIDE_CHILDREN)
    ? metrics.mOverflowArea : nsRect(0, 0, metrics.width, metrics.height);
  if (aMinWidth)
    *aMinWidth = metrics.mMaxElementWidth;
}

RZIntrinsic*
nsFlexFrame::Measure(nsPresContext* aPresContext,
                     const nsHTMLReflowState& aState, RZFlexItem& aItem)
{
  for (PRInt32 i = 0; i < mIntrinsics.Count(); ++i) {
    RZIntrinsic* entry = NS_STATIC_CAST(RZIntrinsic*, mIntrinsics.ElementAt(i));
    if (entry->frame == aItem.frame)
      return entry;
  }
  RZIntrinsic* entry = new RZIntrinsic;
  if (!entry)
    return nsnull;
  nscoord minWidth = 0;
  ReflowItem(aPresContext, aState, aItem, NS_UNCONSTRAINEDSIZE,
             NS_UNCONSTRAINEDSIZE, NS_UNCONSTRAINEDSIZE, &minWidth);
  entry->frame = aItem.frame;
  entry->min = minWidth;
  entry->max = PR_MAX(aItem.used.width, minWidth);
  mIntrinsics.AppendElement(entry);
  return entry;
}

PR_STATIC_CALLBACK(int)
RZCompareOrder(const void* a, const void* b, void*)
{
  const RZFlexItem* x = *NS_STATIC_CAST(RZFlexItem* const*, a);
  const RZFlexItem* y = *NS_STATIC_CAST(RZFlexItem* const*, b);
  if (x->order != y->order)
    return x->order - y->order;
  return x < y ? -1 : (x > y ? 1 : 0);  // document order
}

// Resolves the flexible lengths of one flex line (CSS flexbox 9.7).
static void RZFlexLine(RZFlexItem** aItems, PRInt32 aCount, nscoord aSpace)
{
  PRInt32 i;
  nscoord used = 0;
  for (i = 0; i < aCount; ++i)
    used += aItems[i]->base;
  PRBool growing = used < aSpace;
  for (i = 0; i < aCount; ++i) {
    RZFlexItem* item = aItems[i];
    item->size = item->base;
    item->frozen = growing ? item->grow <= 0.0f
      : item->shrink <= 0.0f || item->base <= item->floor;
  }

  for (PRInt32 pass = 0; pass <= aCount; ++pass) {
    nscoord free = aSpace;
    float weights = 0.0f;
    float factors = 0.0f;
    for (i = 0; i < aCount; ++i) {
      RZFlexItem* item = aItems[i];
      free -= item->frozen ? item->size : item->base;
      if (!item->frozen) {
        weights += growing ? item->grow : float(item->base) * item->shrink;
        factors += growing ? item->grow : item->shrink;
      }
    }
    if (weights <= 0.0f || (growing ? free <= 0 : free >= 0))
      return;
    // a sum of factors below 1 takes only that part of the space
    float total = factors < 1.0f ? weights / factors : weights;

    PRBool clamped = PR_FALSE;
    for (i = 0; i < aCount; ++i) {
      RZFlexItem* item = aItems[i];
      if (item->frozen)
        continue;
      float weight = growing ? item->grow : float(item->base) * item->shrink;
      nscoord size = item->base + NSToCoordRound(float(free) * weight / total);
      nscoord limited = growing ? RZClamp(size, 0, item->maxWidth)
                                : PR_MAX(size, item->floor);
      item->size = limited;
      if (limited != size) {
        item->frozen = PR_TRUE;
        clamped = PR_TRUE;
      }
    }
    if (!clamped)
      return;
  }
}

// Offset of the first item and the extra gap between items for
// justify-content.
static void RZJustify(PRUint8 aPack, nscoord aFree, PRInt32 aCount,
                      nscoord& aStart, nscoord& aGap)
{
  aStart = aGap = 0;
  if (aFree <= 0)
    return;
  if (aPack == NS_STYLE_BOX_PACK_CENTER)
    aStart = aFree / 2;
  else if (aPack == NS_STYLE_BOX_PACK_END)
    aStart = aFree;
  else if (aPack == NS_STYLE_BOX_PACK_JUSTIFY && aCount > 1)
    aGap = aFree / (aCount - 1);
}

// a gap property: length, or percentage of the container's size
static nscoord
RZGap(const nsStyleCoord& aCoord, nscoord aBase)
{
  if (aCoord.GetUnit() == eStyleUnit_Coord)
    return PR_MAX(0, aCoord.GetCoordValue());
  if (aCoord.GetUnit() == eStyleUnit_Percent && aBase != NS_UNCONSTRAINEDSIZE)
    return PR_MAX(0, NSToCoordRound(float(aBase) * aCoord.GetPercentValue()));
  return 0;
}

NS_IMETHODIMP
nsFlexFrame::Reflow(nsPresContext*          aPresContext,
                    nsHTMLReflowMetrics&     aMetrics,
                    const nsHTMLReflowState& aReflowState,
                    nsReflowStatus&          aStatus)
{
  nsAutoSpaceManager autoSpaceManager(
    NS_CONST_CAST(nsHTMLReflowState&, aReflowState));
  autoSpaceManager.CreateSpaceManagerFor(aPresContext, this);
  ClearLineCursor();

  const nsMargin& bp = aReflowState.mComputedBorderPadding;
  nscoord width = aReflowState.mComputedWidth;
  nscoord height = aReflowState.mComputedHeight;
  nsSize oldSize = GetSize();

  const nsStyleXUL* style = GetStyleXUL();
  PRBool column = style->mBoxOrient == NS_STYLE_BOX_ORIENT_VERTICAL;
  PRBool wrap = style->mBoxOrient == NS_STYLE_BOX_ORIENT_WRAP;

  // the items that are on the way of an incremental reflow
  nsVoidArray onPath;
  if (aReflowState.reason == eReflowReason_Incremental) {
    nsReflowPath::iterator iter = aReflowState.path->FirstChild();
    nsReflowPath::iterator end = aReflowState.path->EndChildren();
    for (; iter != end; ++iter)
      onPath.AppendElement(*iter);
  }

  // Collect the items.
  PRInt32 count = 0;
  line_iterator line;
  for (line = begin_lines(); line != end_lines(); ++line)
    count += line->GetChildCount();
  RZFlexItem* items = new RZFlexItem[count + 1];
  RZFlexItem** sorted = new RZFlexItem*[count + 1];
  if (!items || !sorted) {
    delete[] items;
    delete[] sorted;
    return NS_ERROR_OUT_OF_MEMORY;
  }

  PRInt32 n = 0;
  for (line = begin_lines(); line != end_lines(); ++line) {
    if (!line->IsBlock()) {
      // Only placeholders of positioned elements matter here.
      nsIFrame* child = line->mFirstChild;
      for (PRInt32 i = line->GetChildCount(); i > 0;
           --i, child = child->GetNextSibling()) {
        if (child->GetType() == nsLayoutAtoms::placeholderFrame) {
          nsSize avail(0, 0);
          nsHTMLReflowState state(aPresContext, aReflowState, child, avail,
            (child->GetStateBits() & NS_FRAME_FIRST_REFLOW)
              ? eReflowReason_Initial : eReflowReason_Resize);
          nsHTMLReflowMetrics metrics(PR_FALSE);
          nsReflowStatus status;
          ReflowChild(child, aPresContext, metrics, state, bp.left, bp.top,
                      0, status);
          FinishReflowChild(child, aPresContext, &state, metrics,
                            bp.left, bp.top, 0);
        }
        else {
          child->SetRect(nsRect(bp.left, bp.top, 0, 0));
        }
      }
      line->mBounds.SetRect(bp.left, bp.top, 0, 0);
      line->SetCombinedArea(line->mBounds);
      line->ClearDirty();
      continue;
    }

    RZFlexItem& item = items[n];
    item.frame = line->mFirstChild;
    item.line = line;
    item.order = item.frame->GetStyleXUL()->mBoxOrdinal;
    item.reflowed = PR_FALSE;
    item.pos = item.frame->GetPosition();

    item.onPath = onPath.IndexOf(item.frame) >= 0;
    nsFrameState bits = item.frame->GetStateBits();
    if (bits & NS_FRAME_FIRST_REFLOW)
      item.reason = eReflowReason_Initial;
    else if (aReflowState.reason == eReflowReason_StyleChange)
      item.reason = eReflowReason_StyleChange;
    else if (bits & (NS_FRAME_IS_DIRTY | NS_FRAME_HAS_DIRTY_CHILDREN))
      item.reason = eReflowReason_Dirty;
    else
      item.reason = eReflowReason_Resize;
    if (item.onPath || item.reason != eReflowReason_Resize)
      ForgetIntrinsic(item.frame);

    InitItem(aPresContext, aReflowState, item, width);

    float flex = item.frame->GetStyleXUL()->mBoxFlex;
    item.grow = flex >= NS_STYLE_BOX_FLEX_ZERO_BASIS
      ? flex - NS_STYLE_BOX_FLEX_ZERO_BASIS : flex;
    item.shrink = item.frame->GetStyleXUL()->mBoxShrink;
    {
      const nsStyleCoord& basis = item.frame->GetStyleXUL()->mBoxBasis;
      nscoord against = column ? height : width;
      item.basis = -1;
      if (basis.GetUnit() == eStyleUnit_Coord)
        item.basis = basis.GetCoordValue();
      else if (basis.GetUnit() == eStyleUnit_Percent &&
               against != NS_UNCONSTRAINEDSIZE)
        item.basis = NSToCoordRound(float(against) * basis.GetPercentValue());
      if (item.basis >= 0 &&
          item.frame->GetStylePosition()->mBoxSizing !=
            NS_STYLE_BOX_SIZING_BORDER)
        item.basis += column ? item.bp.top + item.bp.bottom
                             : item.bp.left + item.bp.right;
    }
    item.align = item.frame->GetStyleXUL()->mBoxAlignSelf;
    if (item.align == NS_STYLE_BOX_ALIGN_AUTO)
      item.align = style->mBoxAlign;
    sorted[n] = &item;
    ++n;
  }
  NS_QuickSort(sorted, n, sizeof(RZFlexItem*), RZCompareOrder, nsnull);

  nscoord contentWidth = 0;
  nscoord contentHeight = 0;
  nscoord minContentWidth = 0;
  PRInt32 i;

  const nscoord colGap = RZGap(GetStyleColumn()->mColumnGap, width);
  const nscoord rowGap = RZGap(style->mRowGap, height);

  if (GetStyleDisplay()->mDisplay == NS_STYLE_DISPLAY_CSS_GRID) {
    LayoutGrid(aPresContext, aReflowState, sorted, n, width, height, bp,
               contentWidth, contentHeight, minContentWidth);
  }
  else if (!column) {
    for (i = 0; i < n; ++i) {
      RZFlexItem& item = *sorted[i];
      PRBool zeroBasis = item.frame->GetStyleXUL()->mBoxFlex >=
                         NS_STYLE_BOX_FLEX_ZERO_BASIS;
      RZIntrinsic* intrinsic = nsnull;
      if (aMetrics.mComputeMEW || width == NS_UNCONSTRAINEDSIZE ||
          (!item.hasWidth && !zeroBasis) || item.minWidth < 0)
        intrinsic = Measure(aPresContext, aReflowState, item);

      nscoord minContent = intrinsic ? intrinsic->min : item.cssWidth;
      if (item.minWidth >= 0)
        item.floor = item.minWidth;
      else if (item.frame->GetStyleDisplay()->IsScrollableOverflow())
        item.floor = 0;
      else
        item.floor = item.hasWidth ? PR_MIN(minContent, item.cssWidth)
                                   : minContent;
      if (item.maxWidth != NS_UNCONSTRAINEDSIZE)
        item.floor = PR_MIN(item.floor, item.maxWidth);

      if (zeroBasis && width != NS_UNCONSTRAINEDSIZE)
        // The parser keeps a percentage flex-basis as the grow weight (see
        // ParseFlex), which splits one line in proportion.  To break lines
        // the basis itself is needed.
        item.base = wrap && item.grow > 1.0f
          ? NSToCoordRound(float(width) * item.grow / 100.0f) : 0;
      else if (item.basis >= 0)
        item.base = item.basis;
      else if (item.hasWidth)
        item.base = item.cssWidth;
      else
        item.base = intrinsic ? intrinsic->max : 0;
      item.base = RZClamp(item.base, 0, item.maxWidth);

      nscoord outer = RZClamp(item.base, item.floor, item.maxWidth) +
                      item.MarginWidth();
      contentWidth += outer + (i ? colGap : 0);
      nscoord outerMin = item.floor + item.MarginWidth();
      minContentWidth = wrap ? PR_MAX(minContentWidth, outerMin)
                             : minContentWidth + outerMin + (i ? colGap : 0);
    }
    if (width != NS_UNCONSTRAINEDSIZE)
      contentWidth = width;
    else
      contentWidth = RZClamp(contentWidth, aReflowState.mComputedMinWidth,
                             aReflowState.mComputedMaxWidth);

    // Lay out line by line.
    PRInt32 from = 0;
    nscoord y = bp.top;
    while (from < n) {
      PRInt32 to = from;
      nscoord taken = 0;
      while (to < n) {
        nscoord outer =
          RZClamp(sorted[to]->base, sorted[to]->floor, sorted[to]->maxWidth) +
          sorted[to]->MarginWidth() + (to > from ? colGap : 0);
        if (wrap && to > from && taken + outer > contentWidth)
          break;
        taken += outer;
        ++to;
      }

      nscoord margins = colGap * (to - from - 1);
      for (i = from; i < to; ++i)
        margins += sorted[i]->MarginWidth();
      RZFlexLine(sorted + from, to - from, contentWidth - margins);

      nscoord lineHeight = 0;
      nscoord free = contentWidth - colGap * (to - from - 1);
      PRInt32 autoMargins = 0;
      for (i = from; i < to; ++i) {
        RZFlexItem& item = *sorted[i];
        item.size = RZClamp(item.size, item.floor, item.maxWidth);
        ReflowItem(aPresContext, aReflowState, item, item.size, item.size,
                   NS_UNCONSTRAINEDSIZE, nsnull);
        free -= item.used.width + item.MarginWidth();
        autoMargins += (item.autoLeft ? 1 : 0) + (item.autoRight ? 1 : 0);
        lineHeight = PR_MAX(lineHeight,
                            item.used.height + item.MarginHeight());
      }
      if (!wrap && height != NS_UNCONSTRAINEDSIZE)
        lineHeight = height;
      else if (!wrap)
        lineHeight = RZClamp(lineHeight, aReflowState.mComputedMinHeight,
                             aReflowState.mComputedMaxHeight);

      nscoord start = 0, gap = 0, share = 0;
      if (autoMargins && free > 0)
        share = free / autoMargins;
      else
        RZJustify(style->mBoxPack, free, to - from, start, gap);

      nscoord x = bp.left + start;
      for (i = from; i < to; ++i) {
        RZFlexItem& item = *sorted[i];
        nscoord space = lineHeight - item.used.height - item.MarginHeight();
        nscoord top = item.margin.top;
        if (item.autoTop || item.autoBottom) {
          if (space > 0)
            top += item.autoTop ? (item.autoBottom ? space / 2 : space) : 0;
        }
        else if (item.align == NS_STYLE_BOX_ALIGN_CENTER) {
          top += space / 2;
        }
        else if (item.align == NS_STYLE_BOX_ALIGN_END) {
          top += space;
        }
        else if (item.align == NS_STYLE_BOX_ALIGN_STRETCH &&
                 !item.hasHeight && !item.replaced && space > 0) {
          nscoord stretched = RZClamp(item.used.height + space,
                                      item.minHeight, item.maxHeight);
          // A flex container has to place its own items again; anything
          // else only gets a taller box.
          if (item.frame->GetStyleDisplay()->mDisplay ==
              NS_STYLE_DISPLAY_FLEX) {
            ReflowItem(aPresContext, aReflowState, item, item.size, item.size,
                       stretched, nsnull);
          }
          else {
            item.used.height = stretched;
            item.frame->SetSize(item.used);
            item.overflow.height = PR_MAX(item.overflow.height, stretched);
          }
        }
        if (item.autoLeft)
          x += share;
        x += item.margin.left;
        item.pos.MoveTo(x, y + top);
        x += item.used.width + item.margin.right + gap + colGap;
        if (item.autoRight)
          x += share;
      }
      y += lineHeight;
      if (to < n)
        y += rowGap;
      from = to;
    }
    contentHeight = y - bp.top;
  }
  else {
    PRBool shrinkWrap = width == NS_UNCONSTRAINEDSIZE;
    contentWidth = shrinkWrap ? 0 : width;
    for (i = 0; i < n; ++i) {
      RZFlexItem& item = *sorted[i];
      PRBool fits = item.align == NS_STYLE_BOX_ALIGN_STRETCH &&
                    !item.autoLeft && !item.autoRight &&
                    !item.replaced && !shrinkWrap;
      if (aMetrics.mComputeMEW || shrinkWrap || (!item.hasWidth && !fits)) {
        RZIntrinsic* intrinsic = Measure(aPresContext, aReflowState, item);
        if (intrinsic) {
          nscoord max = item.hasWidth ? item.cssWidth : intrinsic->max;
          if (shrinkWrap)
            contentWidth = PR_MAX(contentWidth, max + item.MarginWidth());
          nscoord min = item.hasWidth ? item.cssWidth : intrinsic->min;
          minContentWidth = PR_MAX(minContentWidth, min + item.MarginWidth());
        }
      }
    }
    if (shrinkWrap)
      contentWidth = RZClamp(contentWidth, aReflowState.mComputedMinWidth,
                             aReflowState.mComputedMaxWidth);

    nscoord used = 0;
    float growSum = 0.0f;
    PRInt32 autoMargins = 0;
    for (i = 0; i < n; ++i) {
      RZFlexItem& item = *sorted[i];
      nscoord room = PR_MAX(0, contentWidth - item.MarginWidth());
      nscoord itemWidth;
      if (item.hasWidth) {
        itemWidth = item.cssWidth;
      }
      else if (item.replaced) {
        itemWidth = NS_UNCONSTRAINEDSIZE;
      }
      else if (item.align == NS_STYLE_BOX_ALIGN_STRETCH &&
               !item.autoLeft && !item.autoRight) {
        itemWidth = room;
      }
      else {
        RZIntrinsic* intrinsic = Measure(aPresContext, aReflowState, item);
        itemWidth = intrinsic
          ? PR_MAX(intrinsic->min, PR_MIN(intrinsic->max, room)) : room;
      }
      if (itemWidth != NS_UNCONSTRAINEDSIZE)
        itemWidth = RZClamp(itemWidth, PR_MAX(0, item.minWidth),
                            item.maxWidth);
      item.size = itemWidth;
      ReflowItem(aPresContext, aReflowState, item,
                 itemWidth == NS_UNCONSTRAINEDSIZE ? room : itemWidth,
                 itemWidth, NS_UNCONSTRAINEDSIZE, nsnull);
      if (item.basis >= 0) {
        // The basis replaces the height, but only scroll containers may
        // start out lower than their content.
        nscoord wanted = item.basis;
        if (!item.hasHeight &&
            !item.frame->GetStyleDisplay()->IsScrollableOverflow())
          wanted = PR_MAX(wanted, item.used.height);
        wanted = RZClamp(wanted, item.minHeight, item.maxHeight);
        if (wanted != item.used.height)
          ReflowItem(aPresContext, aReflowState, item, item.used.width,
                     item.size, wanted, nsnull);
      }
      used += item.used.height + item.MarginHeight() + (i ? rowGap : 0);
      growSum += item.grow;
      autoMargins += (item.autoTop ? 1 : 0) + (item.autoBottom ? 1 : 0);
    }

    nscoord mainSize = height != NS_UNCONSTRAINEDSIZE
      ? height : RZClamp(used, aReflowState.mComputedMinHeight,
                         aReflowState.mComputedMaxHeight);
    nscoord free = mainSize - used;

    if (free > 0 && growSum > 0.0f) {
      float total = growSum < 1.0f ? 1.0f : growSum;
      nscoord handed = 0;
      for (i = 0; i < n; ++i) {
        RZFlexItem& item = *sorted[i];
        if (item.grow <= 0.0f)
          continue;
        nscoord extra = NSToCoordRound(float(free) * item.grow / total);
        nscoord grown = RZClamp(item.used.height + extra, item.minHeight,
                                item.maxHeight);
        handed += grown - item.used.height;
        ReflowItem(aPresContext, aReflowState, item, item.used.width,
                   item.size, grown, nsnull);
      }
      free -= handed;
    }
    else if (free < 0 && height != NS_UNCONSTRAINEDSIZE) {
      // Only scroll containers and empty items can be made smaller than
      // their content.  item.size is their width here, so keep it aside.
      nscoord* widths = new nscoord[n];
      if (widths) {
        nscoord margins = n > 1 ? rowGap * (n - 1) : 0;
        for (i = 0; i < n; ++i) {
          RZFlexItem& item = *sorted[i];
          widths[i] = item.size;
          margins += item.MarginHeight();
          item.base = item.used.height;
          PRBool shrinkable =
            item.frame->GetStyleDisplay()->IsScrollableOverflow() ||
            !item.frame->GetFirstChild(nsnull);
          item.floor = shrinkable
            ? PR_MAX(item.minHeight, item.bp.top + item.bp.bottom)
            : item.base;
          item.grow = 0.0f;
        }
        RZFlexLine(sorted, n, mainSize - margins);
        free = mainSize - margins;
        for (i = 0; i < n; ++i) {
          RZFlexItem& item = *sorted[i];
          nscoord smaller = item.size;
          item.size = widths[i];
          if (smaller < item.used.height)
            ReflowItem(aPresContext, aReflowState, item, item.used.width,
                       item.size, smaller, nsnull);
          free -= item.used.height;
        }
        delete[] widths;
      }
    }

    nscoord start = 0, gap = 0, share = 0;
    if (autoMargins && free > 0)
      share = free / autoMargins;
    else
      RZJustify(style->mBoxPack, free, n, start, gap);

    nscoord y = bp.top + start;
    for (i = 0; i < n; ++i) {
      RZFlexItem& item = *sorted[i];
      nscoord space = contentWidth - item.used.width - item.MarginWidth();
      nscoord x = bp.left + item.margin.left;
      if (item.autoLeft || item.autoRight) {
        if (space > 0 && item.autoLeft)
          x += item.autoRight ? space / 2 : space;
      }
      else if (item.align == NS_STYLE_BOX_ALIGN_CENTER) {
        x += space / 2;
      }
      else if (item.align == NS_STYLE_BOX_ALIGN_END) {
        x += space;
      }
      if (item.autoTop)
        y += share;
      y += item.margin.top;
      item.pos.MoveTo(x, y);
      y += item.used.height + item.margin.bottom + gap + rowGap;
      if (item.autoBottom)
        y += share;
    }
    contentHeight = mainSize;
  }

  aMetrics.width = contentWidth + bp.left + bp.right;
  aMetrics.height = bp.top + bp.bottom +
    (height != NS_UNCONSTRAINEDSIZE
       ? height : RZClamp(contentHeight, aReflowState.mComputedMinHeight,
                          aReflowState.mComputedMaxHeight));

  // Move the items into place and keep the block's lines up to date.
  nsRect overflow(0, 0, aMetrics.width, aMetrics.height);
  for (i = 0; i < n; ++i) {
    RZFlexItem& item = *sorted[i];
    item.frame->SetPosition(item.pos);
    nsContainerFrame::PositionFrameView(item.frame);
    nsContainerFrame::PositionChildViews(item.frame);

    nsRect bounds(item.pos.x, item.pos.y, item.used.width, item.used.height);
    nsRect area = item.overflow + item.pos;
    area.UnionRect(area, bounds);
    item.line->mBounds = bounds;
    item.line->SetCombinedArea(area);
    item.line->ClearDirty();
    overflow.UnionRect(overflow, area);
  }
  delete[] items;
  delete[] sorted;

  mAscent = aMetrics.height;
  if (!mLines.empty()) {
    nsIFrame* child = mLines.front()->mFirstChild;
    if (child && child->GetSize().height > 0)
      mAscent = PR_MIN(aMetrics.height,
                       child->GetPosition().y + child->GetSize().height);
  }
  aMetrics.ascent = mAscent;
  aMetrics.descent = aMetrics.height - mAscent;
  if (aMetrics.mComputeMEW) {
    aMetrics.mMaxElementWidth = bp.left + bp.right +
      (aReflowState.mStylePosition->mWidth.GetUnit() == eStyleUnit_Coord
         ? contentWidth : minContentWidth);
  }
  aMetrics.mMaximumWidth = aMetrics.width;
  aMetrics.mOverflowArea = overflow;
  mState &= ~NS_FRAME_FIRST_REFLOW;

  if (mAbsoluteContainer.HasAbsoluteFrames()) {
    // the containing block is the padding box
    const nsMargin& padding = aReflowState.mComputedPadding;
    nsMargin border = bp - padding;
    nscoord cbWidth = aMetrics.width - border.left - border.right;
    nscoord cbHeight = aMetrics.height - border.top - border.bottom;
    nsRect childBounds;
    if (aReflowState.reason == eReflowReason_Incremental) {
      mAbsoluteContainer.IncrementalReflow(this, aPresContext, aReflowState,
                                           cbWidth, cbHeight);
    }
    mAbsoluteContainer.Reflow(this, aPresContext, aReflowState, cbWidth,
                              cbHeight, &childBounds);
    aMetrics.mOverflowArea.UnionRect(aMetrics.mOverflowArea, childBounds);
  }
  FinishAndStoreOverflow(&aMetrics);

  nsSize newSize(aMetrics.width, aMetrics.height);
  if (newSize != oldSize ||
      aReflowState.reason != eReflowReason_Resize) {
    Invalidate(aMetrics.mOverflowArea, PR_FALSE);
  }

  aStatus = NS_FRAME_COMPLETE;
  return NS_OK;
}

// ------------------------------------------------------------------------
// display: grid.  The parsing of track lists, the placement of items and the
// sizing of tracks are in rzGridCore.cpp; this feeds it from the styles and
// reflows the items.

static const char*
RZText(const nsCOMPtr<nsIAtom>& aAtom)
{
  const char* text = "";
  if (aAtom)
    aAtom->GetUTF8String(&text);
  return text;
}

// Whether a grid-area value is the name of an area (and not line numbers).
static PRBool
RZIsAreaName(const char* aText)
{
  return *aText && !(*aText >= '0' && *aText <= '9') && *aText != '-' &&
         !strchr(aText, '/') && strcmp(aText, "auto") &&
         strncmp(aText, "span", 4);
}

// The column and row of an item, from grid-area, grid-column and grid-row.
static void
RZPlacement(const nsStyleXUL* aStyle, const RZGridArea* aAreas, int aAreaCount,
            int aColumns, int aRows, RZGridItem& aItem)
{
  aItem.col = aItem.row = -1;
  aItem.colSpan = aItem.rowSpan = 1;

  const char* area = RZText(aStyle->mGridArea);
  if (RZIsAreaName(area)) {
    for (int i = 0; i < aAreaCount; ++i) {
      if (!strcmp(aAreas[i].name, area)) {
        aItem.col = aAreas[i].col;
        aItem.row = aAreas[i].row;
        aItem.colSpan = aAreas[i].colSpan;
        aItem.rowSpan = aAreas[i].rowSpan;
        return;
      }
    }
    return;   // unknown name: place it like any other item
  }

  nsCAutoString column(RZText(aStyle->mGridColumn));
  nsCAutoString row(RZText(aStyle->mGridRow));
  if (*area) {
    // row-start / column-start / row-end / column-end
    nsCAutoString parts[4];
    int n = 0;
    for (const char* c = area; *c; ++c) {
      if (*c == '/') {
        if (++n > 3)
          break;
      }
      else {
        parts[n].Append(*c);
      }
    }
    for (int i = 0; i < 4; ++i)
      parts[i].Trim(" ");
    row = parts[0];
    if (!parts[2].IsEmpty())
      row += NS_LITERAL_CSTRING(" / ") + parts[2];
    column = parts[1];
    if (!parts[3].IsEmpty())
      column += NS_LITERAL_CSTRING(" / ") + parts[3];
  }
  if (!column.IsEmpty())
    RZGridParseLine(column.get(), aColumns, &aItem.col, &aItem.colSpan);
  if (!row.IsEmpty())
    RZGridParseLine(row.get(), aRows, &aItem.row, &aItem.rowSpan);
}

// There is no display: contents. Pages use it for a wrapper whose children
// name areas of the grid around it; without help the wrapper would be placed
// as one more item, in whatever cell is free. Give it the rectangle around
// the areas its children name instead.
static void
RZPlaceWrapper(nsIFrame* aWrapper, const RZGridArea* aAreas, int aAreaCount,
               RZGridItem& aItem)
{
  const nsStyleXUL* own = aWrapper->GetStyleXUL();
  if (aItem.col >= 0 || aItem.row >= 0 || *RZText(own->mGridArea) ||
      *RZText(own->mGridColumn) || *RZText(own->mGridRow) ||
      RZ_IS_FLEX_CONTAINER(aWrapper->GetStyleDisplay()->mDisplay))
    return;

  int left = RZG_MAX_TRACKS, top = RZG_MAX_TRACKS, right = 0, bottom = 0;
  for (nsIFrame* kid = aWrapper->GetFirstChild(nsnull); kid;
       kid = kid->GetNextSibling()) {
    const char* name = RZText(kid->GetStyleXUL()->mGridArea);
    if (!*name)
      continue;
    for (int i = 0; i < aAreaCount; ++i) {
      if (!strcmp(aAreas[i].name, name)) {
        left = PR_MIN(left, aAreas[i].col);
        top = PR_MIN(top, aAreas[i].row);
        right = PR_MAX(right, aAreas[i].col + aAreas[i].colSpan);
        bottom = PR_MAX(bottom, aAreas[i].row + aAreas[i].rowSpan);
        break;
      }
    }
  }
  if (right) {
    aItem.col = left;
    aItem.row = top;
    aItem.colSpan = right - left;
    aItem.rowSpan = bottom - top;
  }
}

// the size of the tracks an item spans, and where they start
static nscoord
RZSpanSize(const int* aSizes, const nscoord* aStarts, int aStart, int aSpan)
{
  int last = aStart + aSpan - 1;
  return aStarts[last] + aSizes[last] - aStarts[aStart];
}

static void
RZTrackStarts(const RZGridTrack* aTracks, const int* aSizes, int aCount,
              nscoord aGap, nscoord aFrom, nscoord* aStarts)
{
  nscoord at = aFrom;
  for (int i = 0; i < aCount; ++i) {
    // the gap of a collapsed auto-fit track collapses with it
    if (i && !(aTracks[i].autoFit && !aSizes[i]))
      at += aGap;
    aStarts[i] = at;
    at += aSizes[i];
  }
}

struct RZGridWork {
  RZGridTrack columns[RZG_MAX_TRACKS], rows[RZG_MAX_TRACKS];
  int columnSizes[RZG_MAX_TRACKS], rowSizes[RZG_MAX_TRACKS];
  nscoord columnStarts[RZG_MAX_TRACKS], rowStarts[RZG_MAX_TRACKS];
  RZGridArea areas[RZG_MAX_AREAS];
  RZGridTrack implicit[RZG_MAX_TRACKS];
};

void
nsFlexFrame::LayoutGrid(nsPresContext* aPresContext,
                        const nsHTMLReflowState& aState, RZFlexItem** aItems,
                        PRInt32 aCount, nscoord aWidth, nscoord aHeight,
                        const nsMargin& aBorderPadding, nscoord& aContentWidth,
                        nscoord& aContentHeight, nscoord& aMinContentWidth)
{
  const nsStyleXUL* style = GetStyleXUL();
  PRInt32 count = PR_MAX(aCount, 1);
  RZGridWork* work = new RZGridWork;
  RZGridItem* places = new RZGridItem[count];
  RZGridContribution* sizes = new RZGridContribution[count];
  if (!work || !places || !sizes) {
    delete work;
    delete[] places;
    delete[] sizes;
    return;
  }

  RZGridUnits units;
  units.px = aPresContext->IntScaledPixelsToTwips(1);
  units.em = GetStyleFont()->mFont.size;
  units.rem = units.em;
  nsIFrame* f;
  for (f = this; f; f = f->GetParent()) {
    nsIContent* content = f->GetContent();
    if (content && !content->GetParent())
      units.rem = f->GetStyleFont()->mFont.size;
  }

  const nsStyleCoord& columnGapStyle = GetStyleColumn()->mColumnGap;
  nscoord colGap = RZGap(columnGapStyle, aWidth);
  nscoord rowGap = RZGap(style->mRowGap, aHeight);
  int widthAvail = aWidth == NS_UNCONSTRAINEDSIZE ? -1 : aWidth;
  int heightAvail = aHeight == NS_UNCONSTRAINEDSIZE ? -1 : aHeight;

  // the explicit grid
  int areaRows = 0, areaCols = 0;
  int areaCount = RZGridParseAreas(RZText(style->mGridAreas), work->areas,
                                   RZG_MAX_AREAS, &areaRows, &areaCols);
  if (areaCount < 0)
    areaCount = areaRows = areaCols = 0;
  int columns = RZGridParseTracks(RZText(style->mGridCols), widthAvail, colGap,
                                  &units, work->columns, RZG_MAX_TRACKS);
  int rows = RZGridParseTracks(RZText(style->mGridRows), heightAvail, rowGap,
                               &units, work->rows, RZG_MAX_TRACKS);

  RZGridTrack autoTrack;
  autoTrack.minType = autoTrack.maxType = RZG_AUTO;
  autoTrack.minValue = autoTrack.maxValue = 0;
  autoTrack.autoFit = 0;
  RZGridTrack autoRow = autoTrack;
  RZGridTrack* implicit = work->implicit;
  if (RZGridParseTracks(RZText(style->mGridAutoRows), heightAvail, rowGap,
                        &units, implicit, RZG_MAX_TRACKS) > 0)
    autoRow = implicit[0];

  while (columns < areaCols && columns < RZG_MAX_TRACKS)
    work->columns[columns++] = autoTrack;
  while (rows < areaRows && rows < RZG_MAX_TRACKS)
    work->rows[rows++] = autoRow;

  // place the items
  PRInt32 i;
  for (i = 0; i < aCount; ++i) {
    RZPlacement(aItems[i]->frame->GetStyleXUL(), work->areas, areaCount,
                columns, rows, places[i]);
    if (areaCount)
      RZPlaceWrapper(aItems[i]->frame, work->areas, areaCount, places[i]);
  }
  const char* flow = RZText(style->mGridFlow);
  PRBool columnFlow = strstr(flow, "column") != nsnull;
  int usedColumns = 0, usedRows = 0;
  RZGridPlace(places, aCount, PR_MAX(columnFlow ? rows : columns, 1),
              columnFlow, strstr(flow, "dense") != nsnull,
              &usedColumns, &usedRows);
  usedColumns = PR_MIN(PR_MAX(usedColumns, columns), RZG_MAX_TRACKS);
  usedRows = PR_MIN(PR_MAX(usedRows, rows), RZG_MAX_TRACKS);
  if (usedColumns < 1)
    usedColumns = 1;
  while (columns < usedColumns)
    work->columns[columns++] = autoTrack;
  while (rows < usedRows)
    work->rows[rows++] = autoRow;

  // column widths from what the items want
  for (i = 0; i < aCount; ++i) {
    RZFlexItem& item = *aItems[i];
    RZGridItem& place = places[i];
    // an item beyond the limit of the grid ends up in the last track
    place.col = PR_MAX(0, PR_MIN(place.col, columns - 1));
    place.colSpan = PR_MAX(1, PR_MIN(place.colSpan, columns - place.col));
    RZIntrinsic* intrinsic = Measure(aPresContext, aState, item);
    nscoord min = intrinsic ? intrinsic->min : 0;
    nscoord max = intrinsic ? intrinsic->max : 0;
    if (item.hasWidth)
      min = max = item.cssWidth;
    if (item.minWidth >= 0)
      min = item.minWidth;
    min = RZClamp(min, PR_MAX(0, item.minWidth), item.maxWidth);
    max = RZClamp(max, min, item.maxWidth);
    sizes[i].start = place.col;
    sizes[i].span = place.colSpan;
    sizes[i].minSize = min + item.MarginWidth();
    sizes[i].maxSize = PR_MAX(min, max) + item.MarginWidth();
  }

  // what the grid cannot get narrower than
  RZGridSizeTracks(work->columns, columns, sizes, aCount, 0, colGap, 0,
                   work->columnSizes);
  RZTrackStarts(work->columns, work->columnSizes, columns, colGap, 0,
                work->columnStarts);
  aMinContentWidth = RZSpanSize(work->columnSizes, work->columnStarts,
                                0, columns);

  PRUint8 pack = style->mBoxPack;
  RZGridSizeTracks(work->columns, columns, sizes, aCount, widthAvail, colGap,
                   pack == NS_STYLE_BOX_PACK_START, work->columnSizes);
  RZTrackStarts(work->columns, work->columnSizes, columns, colGap, 0,
                work->columnStarts);
  nscoord total = RZSpanSize(work->columnSizes, work->columnStarts,
                             0, columns);
  if (widthAvail < 0) {
    aContentWidth = RZClamp(total, aState.mComputedMinWidth,
                            aState.mComputedMaxWidth);
  }
  else {
    aContentWidth = aWidth;
  }
  nscoord start = 0, extra = 0;
  RZJustify(pack, aContentWidth - total, columns, start, extra);
  for (i = 0; i < columns; ++i)
    work->columnStarts[i] += aBorderPadding.left + start + extra * i;

  // the items in their columns, which gives their heights
  for (i = 0; i < aCount; ++i) {
    RZFlexItem& item = *aItems[i];
    RZGridItem& place = places[i];
    place.row = PR_MAX(0, PR_MIN(place.row, rows - 1));
    place.rowSpan = PR_MAX(1, PR_MIN(place.rowSpan, rows - place.row));
    nscoord area = RZSpanSize(work->columnSizes, work->columnStarts,
                              place.col, place.colSpan);
    RZIntrinsic* intrinsic = Measure(aPresContext, aState, item);
    InitItem(aPresContext, aState, item, area);
    nscoord room = PR_MAX(0, area - item.MarginWidth());
    PRUint8 justify = style->mJustifyItems;
    nscoord itemWidth;
    if (item.hasWidth) {
      itemWidth = item.cssWidth;
    }
    else if (item.replaced) {
      itemWidth = NS_UNCONSTRAINEDSIZE;
    }
    else if ((justify == NS_STYLE_BOX_ALIGN_AUTO ||
              justify == NS_STYLE_BOX_ALIGN_STRETCH) &&
             !item.autoLeft && !item.autoRight) {
      itemWidth = room;
    }
    else {
      itemWidth = intrinsic
        ? PR_MAX(intrinsic->min, PR_MIN(intrinsic->max, room)) : room;
    }
    if (itemWidth != NS_UNCONSTRAINEDSIZE)
      itemWidth = RZClamp(itemWidth, PR_MAX(0, item.minWidth), item.maxWidth);
    item.size = itemWidth;
    ReflowItem(aPresContext, aState, item,
               itemWidth == NS_UNCONSTRAINEDSIZE ? room : itemWidth,
               itemWidth, NS_UNCONSTRAINEDSIZE, nsnull);
    nscoord tall = RZClamp(item.used.height, item.minHeight, item.maxHeight) +
                   item.MarginHeight();
    sizes[i].start = place.row;
    sizes[i].span = place.rowSpan;
    sizes[i].minSize = sizes[i].maxSize = tall;
  }

  // row heights
  RZGridSizeTracks(work->rows, rows, sizes, aCount, heightAvail, rowGap,
                   heightAvail >= 0, work->rowSizes);
  RZTrackStarts(work->rows, work->rowSizes, rows, rowGap, 0, work->rowStarts);
  aContentHeight = rows
    ? RZSpanSize(work->rowSizes, work->rowStarts, 0, rows) : 0;
  if (heightAvail < 0 && rows && aContentHeight < aState.mComputedMinHeight) {
    // min-height gives the rows something to share
    RZGridSizeTracks(work->rows, rows, sizes, aCount,
                     aState.mComputedMinHeight, rowGap, 1, work->rowSizes);
    RZTrackStarts(work->rows, work->rowSizes, rows, rowGap, 0,
                  work->rowStarts);
    aContentHeight = RZSpanSize(work->rowSizes, work->rowStarts, 0, rows);
  }
  for (i = 0; i < rows; ++i)
    work->rowStarts[i] += aBorderPadding.top;

  // align the items in their areas
  for (i = 0; i < aCount; ++i) {
    RZFlexItem& item = *aItems[i];
    RZGridItem& place = places[i];
    nscoord areaWidth = RZSpanSize(work->columnSizes, work->columnStarts,
                                   place.col, place.colSpan);
    nscoord areaHeight = RZSpanSize(work->rowSizes, work->rowStarts,
                                    place.row, place.rowSpan);

    nscoord space = areaHeight - item.used.height - item.MarginHeight();
    nscoord top = item.margin.top;
    if (item.autoTop || item.autoBottom) {
      if (space > 0)
        top += item.autoTop ? (item.autoBottom ? space / 2 : space) : 0;
    }
    else if (item.align == NS_STYLE_BOX_ALIGN_CENTER) {
      top += space / 2;
    }
    else if (item.align == NS_STYLE_BOX_ALIGN_END) {
      top += space;
    }
    else if (item.align == NS_STYLE_BOX_ALIGN_STRETCH &&
             !item.hasHeight && !item.replaced && space != 0) {
      nscoord stretched = RZClamp(item.used.height + space,
                                  item.minHeight, item.maxHeight);
      if (RZ_IS_FLEX_CONTAINER(item.frame->GetStyleDisplay()->mDisplay) ||
          item.frame->GetStyleDisplay()->IsScrollableOverflow()) {
        ReflowItem(aPresContext, aState, item, item.used.width,
                   item.used.width, stretched, nsnull);
      }
      else if (stretched > item.used.height) {
        item.used.height = stretched;
        item.frame->SetSize(item.used);
        item.overflow.height = PR_MAX(item.overflow.height, stretched);
      }
    }

    nscoord across = areaWidth - item.used.width - item.MarginWidth();
    nscoord left = item.margin.left;
    if (item.autoLeft || item.autoRight) {
      if (across > 0 && item.autoLeft)
        left += item.autoRight ? across / 2 : across;
    }
    else if (style->mJustifyItems == NS_STYLE_BOX_ALIGN_CENTER) {
      left += across / 2;
    }
    else if (style->mJustifyItems == NS_STYLE_BOX_ALIGN_END) {
      left += across;
    }
    item.pos.MoveTo(work->columnStarts[place.col] + left,
                    work->rowStarts[place.row] + top);
  }

  delete work;
  delete[] places;
  delete[] sizes;
}
