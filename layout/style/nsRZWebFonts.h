/* Web fonts (@font-face) for the GDI font code. */

#ifndef nsRZWebFonts_h___
#define nsRZWebFonts_h___

#include "nsString.h"
#include "nsVoidArray.h"

class nsPresContext;

// One @font-face rule, as the parser found it.
struct RZFontFace {
  nsString        mFamily;
  nsCStringArray  mURLs;     // absolute, in the order to try them
  PRPackedBool    mRegular;  // normal style, weight not above 500
  PRPackedBool    mLatin;    // no unicode-range, or one that has letters
};

class nsRZWebFonts {
public:
  // TRUE once any style sheet has declared a font, so that nothing else has
  // to be done for all other pages.
  static PRBool sHasFaces;

  // Replaces the families in aFamilies that the document declares with
  // @font-face and that are loaded by the private names GDI knows them by.
  // Starts the download of those that are not loaded yet.
  static void Apply(nsPresContext* aPresContext, nsString& aFamilies);

  static void Shutdown();
};

#endif
