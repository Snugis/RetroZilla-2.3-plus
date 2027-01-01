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

#ifndef nsDOMClientRect_h___
#define nsDOMClientRect_h___

#include "nsIDOMClientRect.h"
#include "nsIDOMClientRectList.h"
#include "nsTArray.h"

/**
 * Element.getBoundingClientRect() / getClientRects() results.  All values are
 * in CSS pixels relative to the viewport.
 */
class nsDOMClientRect : public nsIDOMClientRect
{
public:
  // Empty rectangle.
  nsDOMClientRect();

  nsDOMClientRect(float aLeft, float aTop, float aWidth, float aHeight);

  NS_DECL_ISUPPORTS
  NS_DECL_NSIDOMCLIENTRECT

protected:
  virtual ~nsDOMClientRect() {}

  float mTop;
  float mBottom;
  float mLeft;
  float mRight;
  float mWidth;
  float mHeight;
};

class nsDOMClientRectList : public nsIDOMClientRectList
{
public:
  nsDOMClientRectList();
  virtual ~nsDOMClientRectList();

  struct RectData {
    float left, top, width, height;
  };

  void Append(float aLeft, float aTop, float aWidth, float aHeight);

  NS_DECL_ISUPPORTS
  NS_DECL_NSIDOMCLIENTRECTLIST

protected:
  nsTArray<RectData> mRects;
};

#endif /* nsDOMClientRect_h___ */
