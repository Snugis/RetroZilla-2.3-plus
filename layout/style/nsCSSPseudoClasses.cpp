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
 * The Original Code is atom lists for CSS pseudos.
 *
 * The Initial Developer of the Original Code is 
 * Netscape Communications Corporation.
 * Portions created by the Initial Developer are Copyright (C) 1998
 * the Initial Developer. All Rights Reserved.
 *
 * Contributor(s):
 *   L. David Baron <dbaron@dbaron.org>
 *
 * Alternatively, the contents of this file may be used under the terms of
 * either the GNU General Public License Version 2 or later (the "GPL"), or
 * the GNU Lesser General Public License Version 2.1 or later (the "LGPL"),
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
#include "nsCSSPseudoClasses.h"
#include "nsAtomListUtils.h"
#include "nsStaticAtom.h"
#include "nsMemory.h"

// define storage for all atoms
#define CSS_PSEUDO_CLASS(_name, _value) \
  nsICSSPseudoClass* nsCSSPseudoClasses::_name;
#include "nsCSSPseudoClassList.h"
#undef CSS_PSEUDO_CLASS

static const nsStaticAtom CSSPseudoClasses_info[] = {
#define CSS_PSEUDO_CLASS(name_, value_) \
  { value_, (nsIAtom**)&nsCSSPseudoClasses::name_ },
#include "nsCSSPseudoClassList.h"
#undef CSS_PSEUDO_CLASS
};

void nsCSSPseudoClasses::AddRefAtoms()
{
  NS_RegisterStaticAtoms(CSSPseudoClasses_info,
                         NS_ARRAY_LENGTH(CSSPseudoClasses_info));
}

PRBool nsCSSPseudoClasses::IsPseudoClass(nsIAtom *aAtom)
{
  return nsAtomListUtils::IsMember(aAtom,CSSPseudoClasses_info,
                                   NS_ARRAY_LENGTH(CSSPseudoClasses_info));
}

static PRBool IsNthSpace(PRUnichar aChar)
{
  return aChar == ' ' || aChar == '\t' || aChar == '\n' ||
         aChar == '\r' || aChar == '\f';
}

static PRBool IsNthDigit(PRUnichar aChar)
{
  return aChar >= '0' && aChar <= '9';
}

// static
PRBool nsCSSPseudoClasses::IsNthPseudoClass(nsIAtom *aAtom)
{
  return aAtom == nthChild || aAtom == nthLastChild ||
         aAtom == nthOfType || aAtom == nthLastOfType;
}

// static
PRBool nsCSSPseudoClasses::ParseNth(const nsAString& aString,
                                    PRInt32& aA, PRInt32& aB)
{
  const PRUnichar* cur = aString.BeginReading();
  const PRUnichar* end = aString.EndReading();

  while (cur < end && IsNthSpace(*cur)) {
    ++cur;
  }
  if (cur == end) {
    return PR_FALSE;
  }

  // "odd" and "even"
  if (end - cur >= 3 &&
      (*cur == 'o' || *cur == 'O') &&
      (cur[1] == 'd' || cur[1] == 'D') &&
      (cur[2] == 'd' || cur[2] == 'D')) {
    cur += 3;
    while (cur < end && IsNthSpace(*cur)) ++cur;
    if (cur != end) return PR_FALSE;
    aA = 2;
    aB = 1;
    return PR_TRUE;
  }
  if (end - cur >= 4 &&
      (*cur == 'e' || *cur == 'E') &&
      (cur[1] == 'v' || cur[1] == 'V') &&
      (cur[2] == 'e' || cur[2] == 'E') &&
      (cur[3] == 'n' || cur[3] == 'N')) {
    cur += 4;
    while (cur < end && IsNthSpace(*cur)) ++cur;
    if (cur != end) return PR_FALSE;
    aA = 2;
    aB = 0;
    return PR_TRUE;
  }

  PRInt32 sign = 1;
  if (*cur == '+') {
    ++cur;
  }
  else if (*cur == '-') {
    sign = -1;
    ++cur;
  }

  PRBool haveDigits = PR_FALSE;
  PRInt32 value = 0;
  while (cur < end && IsNthDigit(*cur)) {
    haveDigits = PR_TRUE;
    value = value * 10 + (*cur - '0');
    if (value > 1000000) {
      return PR_FALSE;
    }
    ++cur;
  }

  if (cur < end && (*cur == 'n' || *cur == 'N')) {
    ++cur;
    aA = sign * (haveDigits ? value : 1);
    aB = 0;

    while (cur < end && IsNthSpace(*cur)) ++cur;
    if (cur < end) {
      PRInt32 bSign = 1;
      if (*cur == '+') {
        ++cur;
      }
      else if (*cur == '-') {
        bSign = -1;
        ++cur;
      }
      else {
        return PR_FALSE;
      }

      while (cur < end && IsNthSpace(*cur)) ++cur;
      if (cur == end || !IsNthDigit(*cur)) {
        return PR_FALSE;
      }
      PRInt32 b = 0;
      while (cur < end && IsNthDigit(*cur)) {
        b = b * 10 + (*cur - '0');
        if (b > 1000000) {
          return PR_FALSE;
        }
        ++cur;
      }
      aB = bSign * b;
    }
  }
  else {
    if (!haveDigits) {
      return PR_FALSE;
    }
    aA = 0;
    aB = sign * value;
  }

  while (cur < end && IsNthSpace(*cur)) ++cur;
  return cur == end;
}

// static
static void AppendNthInt(nsAString& aString, PRInt32 aValue)
{
  if (aValue < 0) {
    aString.Append(PRUnichar('-'));
    aValue = -aValue;
  }

  PRUnichar buf[16];
  PRInt32 i = 0;
  do {
    buf[i++] = PRUnichar('0' + (aValue % 10));
    aValue /= 10;
  } while (aValue != 0);

  while (i > 0) {
    --i;
    aString.Append(buf[i]);
  }
}

// static
void nsCSSPseudoClasses::ToNthString(PRInt32 aA, PRInt32 aB,
                                     nsAString& aResult)
{
  aResult.Truncate();

  if (aA == 0) {
    AppendNthInt(aResult, aB);
    return;
  }

  if (aA == 1) {
    aResult.AppendLiteral("n");
  }
  else if (aA == -1) {
    aResult.AppendLiteral("-n");
  }
  else {
    AppendNthInt(aResult, aA);
    aResult.Append(PRUnichar('n'));
  }

  if (aB > 0) {
    aResult.Append(PRUnichar('+'));
    AppendNthInt(aResult, aB);
  }
  else if (aB < 0) {
    AppendNthInt(aResult, aB);
  }
}

