/* -*- Mode: C++; tab-width: 2; indent-tabs-mode: nil; c-basic-offset: 2 -*- */
/* ***** BEGIN LICENSE BLOCK *****
 * Version: MPL 1.1/GPL 2.0/LGPL 2.1
 * ***** END LICENSE BLOCK ***** */

/*
 * CSS custom properties ("--name: value") and var(), per element.
 *
 * A declaration block keeps its custom properties and the declarations that
 * use var() as text (RZVarData).  After the rules of an element have been
 * matched, RZApplyVars() computes the element's variables (RZVarMap, which
 * is inherited) and, behind every rule that uses var(), adds a small rule
 * holding the substituted declarations to the rule tree path.  Equal
 * substitutions give the same rule object, so the rule tree keeps sharing
 * and caching style data as usual.
 *
 * The functions are implemented in nsCSSParser.cpp.
 */

#ifndef nsCSSVars_h___
#define nsCSSVars_h___

#include "nsCOMPtr.h"
#include "nsIURI.h"
#include "nsString.h"
#include "nsVoidArray.h"
#include "nsDataHashtable.h"
#include "nsCSSProperty.h"

class nsRuleWalker;

struct RZVarDecl {
  nsString name;          // "--x", or a property or shorthand name
  nsString value;         // as written, without "!important"
  nsString excluded;      // longhands (as chars) that a later one overrode
  nsCSSProperty prop;     // eCSSProperty_UNKNOWN for a custom property
  nsCSSProperty prop2;    // second property of margin-inline and friends
  PRBool important;

  PRBool IsCustom() const { return prop == eCSSProperty_UNKNOWN; }
};

class RZVarData {
public:
  RZVarData() {}
  ~RZVarData();

  RZVarData* Clone() const;

  PRInt32 Count() const { return mItems.Count(); }
  RZVarDecl* At(PRInt32 aIndex) const {
    return NS_STATIC_CAST(RZVarDecl*, mItems.ElementAt(aIndex));
  }
  RZVarDecl* FindName(const nsAString& aName) const;

  // A var() declaration or custom property, replacing an earlier one.
  void Set(const nsAString& aName, const nsAString& aValue,
           nsCSSProperty aProp, nsCSSProperty aProp2, PRBool aImportant);
  void RemoveName(const nsAString& aName);
  // A later plain declaration (or removal) of aProp.
  void Override(nsCSSProperty aProp, PRBool aImportant);
  void AppendToString(nsAString& aString) const;

  nsCOMPtr<nsIURI> mSheetURI;
  nsCOMPtr<nsIURI> mBaseURI;

private:
  nsVoidArray mItems;
};

class RZVarMap {
public:
  RZVarMap(RZVarMap* aParent);

  nsrefcnt AddRef() { return ++mRefCnt; }
  nsrefcnt Release();

  PRBool Get(const nsAString& aName, nsAString& aValue) const;
  void Set(const nsAString& aName, const nsAString& aValue) {
    mOwn.Put(aName, nsString(aValue));
  }

private:
  ~RZVarMap();

  RZVarMap* mParent;
  nsDataHashtable<nsStringHashKey, nsString> mOwn;
  PRUint32 mRefCnt;
};

// True once any stylesheet has used a custom property or var().
PRBool RZVarsInUse();

/*
 * The variables of the element whose rule path ends at the walker's current
 * node, given those of its parent (either may be null).  The result is
 * addrefed.  If aRewalk is set and the path uses var(), the walker is left
 * on a new path that includes the substituted declarations.
 */
RZVarMap* RZApplyVars(nsRuleWalker* aWalker, RZVarMap* aParentVars,
                      PRBool aRewalk);

void RZVarsShutdown();

#endif /* nsCSSVars_h___ */
