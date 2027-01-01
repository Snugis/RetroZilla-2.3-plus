/* -*- Mode: C++; tab-width: 2; indent-tabs-mode: nil; c-basic-offset: 2 -*-
 *
 * ***** BEGIN LICENSE BLOCK *****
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
 * The Original Code is mozilla.org code.
 *
 * The Initial Developer of the Original Code is
 * Boris Zbarsky <bzbarsky@mit.edu>.
 * Portions created by the Initial Developer are Copyright (C) 2001
 * the Initial Developer. All Rights Reserved.
 *
 * Contributor(s):
 *
 * Alternatively, the contents of this file may be used under the terms of
 * either of the GNU General Public License Version 2 or later (the "GPL"),
 * or the GNU Lesser General Public License Version 2.1 or later (the "LGPL"),
 * in which case the provisions of the GPL or the LGPL are applicable instead
 * of those above. If you wish to allow use of your version of this file only
 * under the terms of either the GPL or the LGPL, and not to allow others to
 * use your version of this file under the terms of the MPL, indicate your
 * decision by deleting the provisions above and replace them with the notice
 * and other provisions required by the GPL or the LGPL. If you do not delete
 * the provisions above, a recipient may use your version of this file under
 * the terms of any one of the MPL, the GPL or the LGPL.
 *
 * ***** END LICENSE BLOCK ***** */
#ifndef nsIMediaList_h_
#define nsIMediaList_h_

#include "nsIDOMMediaList.h"
#include "nsAString.h"
#include "nsCOMArray.h"
#include "nsCOMPtr.h"
#include "nsTArray.h"
#include "nsIAtom.h"
#include "nsRect.h"
class nsPresContext;
class nsICSSStyleSheet;
class nsCSSStyleSheet;

/*
 * A media query expression, e.g. (min-width: 300px) or (color).
 * mFeature is the lowercased feature name; mValue is a length in CSS pixels,
 * a number of bits (color, monochrome) or a resolution in dpi.
 */
struct nsMediaExpression {
  nsMediaExpression() : mHasValue(PR_FALSE), mValue(0.0f) {}

  // An atom, but one that has to be kept alive: dynamic atoms die with their
  // last reference.
  nsCOMPtr<nsIAtom> mFeature;
  PRBool   mHasValue;
  float    mValue;
};

/*
 * One comma separated media query: [not | only] media-type [and (expr)]*
 * A query that is not mValid (syntax error or unknown feature) never matches,
 * even when it is negated.
 */
class nsMediaQuery {
public:
  nsMediaQuery()
    : mNegated(PR_FALSE), mOnly(PR_FALSE), mValid(PR_TRUE),
      mHasType(PR_FALSE) {}
  ~nsMediaQuery() {}

  PRBool Matches(nsPresContext* aPresContext) const;
  void ToString(nsAString& aResult) const;

  PRBool mNegated;
  PRBool mOnly;      // "only": serialization only, no effect on matching
  PRBool mValid;
  PRBool mHasType;   // PR_FALSE: no media type given, i.e. "(min-width: 100px)"
  nsCOMPtr<nsIAtom> mType;
  nsTArray<nsMediaExpression> mExpressions;
};

class nsMediaList : public nsIDOMMediaList {
public:
  nsMediaList();

  NS_DECL_ISUPPORTS

  NS_DECL_NSIDOMMEDIALIST

  nsresult GetText(nsAString& aMediaText);
  nsresult SetText(const nsAString& aMediaText);
  PRBool Matches(nsPresContext* aPresContext);
  nsresult SetStyleSheet(nsICSSStyleSheet* aSheet);
  nsresult AppendAtom(nsIAtom* aMediumAtom);
  // Takes ownership of aQuery.
  nsresult AppendQuery(nsMediaQuery* aQuery);

  nsresult Clone(nsMediaList** aResult);

  PRInt32 Count() { return mQueries.Length(); }
  void Clear();

  // PR_TRUE when any live media list contains a feature query such as
  // (min-width: 300px); used to skip the restyle on viewport changes
  // otherwise.
  static PRBool AnyFeatureQueries() { return sListsWithFeatures > 0; }

  /*
   * PR_TRUE when a live media list with feature queries evaluates differently
   * for aOldArea than for the current visible area of aPresContext.  The
   * viewport can change by a pixel or two just because rebuilding the style
   * data shows or hides a scrollbar; restyling for that would never end.
   */
  static PRBool FeatureMatchChanged(nsPresContext* aPresContext,
                                    const nsRect& aOldArea);

protected:
  ~nsMediaList();

  nsresult Delete(const nsAString & aOldMedium);
  nsresult Append(const nsAString & aOldMedium);
  void NoteFeatures(nsMediaQuery* aQuery);

  nsTArray<nsMediaQuery*> mQueries;
  PRBool                  mCountedFeatures;
  static PRInt32          sListsWithFeatures;
  // not refcounted; sheet will let us know when it goes away
  // mStyleSheet is the sheet that needs to be dirtied when this medialist
  // changes
  nsCSSStyleSheet*         mStyleSheet;
};
#endif /* !defined(nsIMediaList_h_) */
