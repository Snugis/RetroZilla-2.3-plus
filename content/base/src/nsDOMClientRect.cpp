/* -*- Mode: C++; tab-width: 2; indent-tabs-mode: nil; c-basic-offset: 2 -*- */
/* ***** BEGIN LICENSE BLOCK *****
 * Version: MPL 1.1/GPL 2.0/LGPL 2.1
 *
 * The contents of this file are subject to the Mozilla Public License Version
 * 1.1 (the "License"); you may not use this file except in compliance with
 * the License. You may obtain a copy of the License at
 * http://www.mozilla.org/MPL/
 *
 * Software distributed under the License is distributed on an "AS IS" basis,
 * WITHOUT WARRANTY OF ANY KIND, either express or implied. See the License
 * for the specific language governing rights and limitations under the
 * License.
 *
 * ***** END LICENSE BLOCK ***** */

#include "nsDOMClientRect.h"
#include "nsContentUtils.h"
#include "nsDOMError.h"

// ---------------------------------------------------------------------
// nsDOMClientRect
// ---------------------------------------------------------------------

nsDOMClientRect::nsDOMClientRect()
  : mTop(0.0f), mBottom(0.0f), mLeft(0.0f), mRight(0.0f),
    mWidth(0.0f), mHeight(0.0f)
{
}

nsDOMClientRect::nsDOMClientRect(float aLeft, float aTop,
                                 float aWidth, float aHeight)
  : mTop(aTop), mBottom(aTop + aHeight), mLeft(aLeft), mRight(aLeft + aWidth),
    mWidth(aWidth), mHeight(aHeight)
{
}

NS_IMPL_ADDREF(nsDOMClientRect)
NS_IMPL_RELEASE(nsDOMClientRect)
NS_INTERFACE_MAP_BEGIN(nsDOMClientRect)
  NS_INTERFACE_MAP_ENTRY(nsIDOMClientRect)
  NS_INTERFACE_MAP_ENTRY(nsISupports)
  NS_INTERFACE_MAP_ENTRY_CONTENT_CLASSINFO(ClientRect)
NS_INTERFACE_MAP_END

NS_IMETHODIMP
nsDOMClientRect::GetTop(float *aTop)
{
  NS_ENSURE_ARG_POINTER(aTop);
  *aTop = mTop;
  return NS_OK;
}

NS_IMETHODIMP
nsDOMClientRect::GetBottom(float *aBottom)
{
  NS_ENSURE_ARG_POINTER(aBottom);
  *aBottom = mBottom;
  return NS_OK;
}

NS_IMETHODIMP
nsDOMClientRect::GetLeft(float *aLeft)
{
  NS_ENSURE_ARG_POINTER(aLeft);
  *aLeft = mLeft;
  return NS_OK;
}

NS_IMETHODIMP
nsDOMClientRect::GetRight(float *aRight)
{
  NS_ENSURE_ARG_POINTER(aRight);
  *aRight = mRight;
  return NS_OK;
}

NS_IMETHODIMP
nsDOMClientRect::GetWidth(float *aWidth)
{
  NS_ENSURE_ARG_POINTER(aWidth);
  *aWidth = mWidth;
  return NS_OK;
}

NS_IMETHODIMP
nsDOMClientRect::GetHeight(float *aHeight)
{
  NS_ENSURE_ARG_POINTER(aHeight);
  *aHeight = mHeight;
  return NS_OK;
}

// ---------------------------------------------------------------------
// nsDOMClientRectList
// ---------------------------------------------------------------------

nsDOMClientRectList::nsDOMClientRectList()
{
}

nsDOMClientRectList::~nsDOMClientRectList()
{
}

NS_IMPL_ADDREF(nsDOMClientRectList)
NS_IMPL_RELEASE(nsDOMClientRectList)
NS_INTERFACE_MAP_BEGIN(nsDOMClientRectList)
  NS_INTERFACE_MAP_ENTRY(nsIDOMClientRectList)
  NS_INTERFACE_MAP_ENTRY(nsISupports)
  NS_INTERFACE_MAP_ENTRY_CONTENT_CLASSINFO(ClientRectList)
NS_INTERFACE_MAP_END

void
nsDOMClientRectList::Append(float aLeft, float aTop, float aWidth,
                            float aHeight)
{
  RectData data;
  data.left = aLeft;
  data.top = aTop;
  data.width = aWidth;
  data.height = aHeight;
  mRects.AppendElement(data);
}

NS_IMETHODIMP
nsDOMClientRectList::GetLength(PRUint32 *aLength)
{
  NS_ENSURE_ARG_POINTER(aLength);
  *aLength = mRects.Length();
  return NS_OK;
}

NS_IMETHODIMP
nsDOMClientRectList::Item(PRUint32 aIndex, nsIDOMClientRect **_retval)
{
  NS_ENSURE_ARG_POINTER(_retval);
  *_retval = nsnull;

  if (aIndex >= mRects.Length()) {
    return NS_OK;
  }

  const RectData& data = mRects[aIndex];
  nsDOMClientRect* rect =
    new nsDOMClientRect(data.left, data.top, data.width, data.height);
  NS_ENSURE_TRUE(rect, NS_ERROR_OUT_OF_MEMORY);

  *_retval = rect;
  NS_ADDREF(*_retval);
  return NS_OK;
}
