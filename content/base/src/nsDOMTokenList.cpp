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

#include "nsDOMTokenList.h"
#include "nsContentUtils.h"
#include "nsDOMError.h"
#include "nsString.h"
#include "nsContentErrors.h"

static PRBool
IsTokenSpace(PRUnichar aChar)
{
  return aChar == ' ' || aChar == '\t' || aChar == '\n' ||
         aChar == '\r' || aChar == '\f';
}

/* A token must be non-empty and must not contain whitespace. */
static PRBool
IsValidToken(const nsAString& aToken)
{
  const PRUnichar* cur = aToken.BeginReading();
  const PRUnichar* end = aToken.EndReading();

  if (cur == end)
    return PR_FALSE;
  for (; cur < end; ++cur) {
    if (IsTokenSpace(*cur))
      return PR_FALSE;
  }
  return PR_TRUE;
}

static PRBool
TokenEquals(const PRUnichar* aStart, PRUint32 aLen, const nsAString& aToken)
{
  const PRUnichar* tok = aToken.BeginReading();
  PRUint32 i;

  if (aLen != aToken.Length())
    return PR_FALSE;
  for (i = 0; i < aLen; i++) {
    if (aStart[i] != tok[i])
      return PR_FALSE;
  }
  return PR_TRUE;
}

nsDOMTokenList::nsDOMTokenList(nsIContent* aElement, nsIAtom* aAttr)
  : mElement(aElement), mAttr(aAttr)
{
}

nsDOMTokenList::~nsDOMTokenList()
{
}

NS_IMPL_ADDREF(nsDOMTokenList)
NS_IMPL_RELEASE(nsDOMTokenList)
NS_INTERFACE_MAP_BEGIN(nsDOMTokenList)
  NS_INTERFACE_MAP_ENTRY(nsIDOMDOMTokenList)
  NS_INTERFACE_MAP_ENTRY(nsISupports)
  NS_INTERFACE_MAP_ENTRY_CONTENT_CLASSINFO(DOMTokenList)
NS_INTERFACE_MAP_END

nsresult
nsDOMTokenList::SetAttrValue(const nsAString& aValue)
{
  if (!mElement)
    return NS_ERROR_NOT_AVAILABLE;
  return mElement->SetAttr(kNameSpaceID_None, mAttr, aValue, PR_TRUE);
}

NS_IMETHODIMP
nsDOMTokenList::GetLength(PRUint32* aLength)
{
  NS_ENSURE_ARG_POINTER(aLength);

  nsAutoString value;
  mElement->GetAttr(kNameSpaceID_None, mAttr, value);

  PRUint32 count = 0;
  const PRUnichar* cur = value.BeginReading();
  const PRUnichar* end = value.EndReading();
  while (cur < end) {
    while (cur < end && IsTokenSpace(*cur))
      cur++;
    if (cur >= end)
      break;
    count++;
    while (cur < end && !IsTokenSpace(*cur))
      cur++;
  }

  *aLength = count;
  return NS_OK;
}

NS_IMETHODIMP
nsDOMTokenList::Item(PRUint32 aIndex, nsAString& aResult)
{
  nsAutoString value;
  mElement->GetAttr(kNameSpaceID_None, mAttr, value);

  aResult.Truncate();

  PRUint32 index = 0;
  const PRUnichar* cur = value.BeginReading();
  const PRUnichar* end = value.EndReading();
  while (cur < end) {
    while (cur < end && IsTokenSpace(*cur))
      cur++;
    if (cur >= end)
      break;
    const PRUnichar* start = cur;
    while (cur < end && !IsTokenSpace(*cur))
      cur++;
    if (index == aIndex) {
      aResult.Assign(start, (PRUint32)(cur - start));
      return NS_OK;
    }
    index++;
  }

  /* Out of range: empty string (the IDL does not allow null). */
  return NS_OK;
}

NS_IMETHODIMP
nsDOMTokenList::Contains(const nsAString& aToken, PRBool* aResult)
{
  NS_ENSURE_ARG_POINTER(aResult);
  if (!IsValidToken(aToken))
    return NS_ERROR_DOM_SYNTAX_ERR;
  *aResult = PR_FALSE;

  nsAutoString value;
  mElement->GetAttr(kNameSpaceID_None, mAttr, value);

  const PRUnichar* cur = value.BeginReading();
  const PRUnichar* end = value.EndReading();
  while (cur < end) {
    while (cur < end && IsTokenSpace(*cur))
      cur++;
    if (cur >= end)
      break;
    const PRUnichar* start = cur;
    while (cur < end && !IsTokenSpace(*cur))
      cur++;
    if (TokenEquals(start, (PRUint32)(cur - start), aToken)) {
      *aResult = PR_TRUE;
      return NS_OK;
    }
  }
  return NS_OK;
}

NS_IMETHODIMP
nsDOMTokenList::Add(const nsAString& aToken)
{
  if (!IsValidToken(aToken))
    return NS_ERROR_DOM_SYNTAX_ERR;

  PRBool present = PR_FALSE;
  nsresult rv = Contains(aToken, &present);
  NS_ENSURE_SUCCESS(rv, rv);
  if (present)
    return NS_OK;

  nsAutoString value;
  PRBool hasAttr =
    mElement->GetAttr(kNameSpaceID_None, mAttr, value) ==
      NS_CONTENT_ATTR_HAS_VALUE;

  if (hasAttr && !value.IsEmpty())
    value.Append(PRUnichar(' '));
  value.Append(aToken);

  return SetAttrValue(value);
}

NS_IMETHODIMP
nsDOMTokenList::Remove(const nsAString& aToken)
{
  if (!IsValidToken(aToken))
    return NS_ERROR_DOM_SYNTAX_ERR;

  nsAutoString value;
  if (mElement->GetAttr(kNameSpaceID_None, mAttr, value) !=
      NS_CONTENT_ATTR_HAS_VALUE) {
    return NS_OK;
  }

  nsAutoString result;
  const PRUnichar* cur = value.BeginReading();
  const PRUnichar* end = value.EndReading();
  while (cur < end) {
    while (cur < end && IsTokenSpace(*cur))
      cur++;
    if (cur >= end)
      break;
    const PRUnichar* start = cur;
    while (cur < end && !IsTokenSpace(*cur))
      cur++;
    PRUint32 len = (PRUint32)(cur - start);
    if (TokenEquals(start, len, aToken))
      continue;
    if (!result.IsEmpty())
      result.Append(PRUnichar(' '));
    result.Append(start, len);
  }

  return SetAttrValue(result);
}

NS_IMETHODIMP
nsDOMTokenList::Toggle(const nsAString& aToken, PRBool* aResult)
{
  NS_ENSURE_ARG_POINTER(aResult);
  if (!IsValidToken(aToken))
    return NS_ERROR_DOM_SYNTAX_ERR;

  PRBool present = PR_FALSE;
  nsresult rv = Contains(aToken, &present);
  NS_ENSURE_SUCCESS(rv, rv);

  if (present) {
    *aResult = PR_FALSE;
    return Remove(aToken);
  }

  *aResult = PR_TRUE;
  return Add(aToken);
}

NS_IMETHODIMP
nsDOMTokenList::Replace(const nsAString& aToken, const nsAString& aNewToken,
                        PRBool* aResult)
{
  NS_ENSURE_ARG_POINTER(aResult);
  if (!IsValidToken(aToken) || !IsValidToken(aNewToken))
    return NS_ERROR_DOM_SYNTAX_ERR;

  *aResult = PR_FALSE;

  PRBool present = PR_FALSE;
  nsresult rv = Contains(aToken, &present);
  NS_ENSURE_SUCCESS(rv, rv);
  if (!present)
    return NS_OK;

  *aResult = PR_TRUE;

  if (aToken.Equals(aNewToken))
    return NS_OK;

  nsAutoString value;
  if (mElement->GetAttr(kNameSpaceID_None, mAttr, value) !=
      NS_CONTENT_ATTR_HAS_VALUE) {
    return NS_OK;
  }

  // Replace the token in place, making sure the new token shows up only once
  // no matter where it already was in the list.
  nsAutoString result;
  const PRUnichar* cur = value.BeginReading();
  const PRUnichar* end = value.EndReading();
  PRBool addedNew = PR_FALSE;
  while (cur < end) {
    while (cur < end && IsTokenSpace(*cur))
      cur++;
    if (cur >= end)
      break;
    const PRUnichar* start = cur;
    while (cur < end && !IsTokenSpace(*cur))
      cur++;
    PRUint32 len = (PRUint32)(cur - start);

    if (TokenEquals(start, len, aToken)) {
      if (!addedNew) {
        if (!result.IsEmpty())
          result.Append(PRUnichar(' '));
        result.Append(aNewToken);
        addedNew = PR_TRUE;
      }
      continue;
    }

    if (TokenEquals(start, len, aNewToken)) {
      if (addedNew)
        continue; // duplicate of the replacement
      if (!result.IsEmpty())
        result.Append(PRUnichar(' '));
      result.Append(start, len);
      addedNew = PR_TRUE;
      continue;
    }

    if (!result.IsEmpty())
      result.Append(PRUnichar(' '));
    result.Append(start, len);
  }

  return SetAttrValue(result);
}
