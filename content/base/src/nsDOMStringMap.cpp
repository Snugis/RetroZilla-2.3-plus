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
 * The Original Code is RetroZilla HTML5 dataset support.
 *
 * The Initial Developer of the Original Code is
 * the RetroZilla project.
 * Portions created by the Initial Developer are Copyright (C) 2026
 * the Initial Developer. All Rights Reserved.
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

#include "nsDOMStringMap.h"
#include "nsDOMError.h"
#include "nsContentUtils.h"
#include "nsIDOMClassInfo.h"

nsDOMStringMap::nsDOMStringMap(nsIContent* aElement)
  : mElement(aElement)
{
}

nsDOMStringMap::~nsDOMStringMap()
{
}

NS_IMPL_ADDREF(nsDOMStringMap)
NS_IMPL_RELEASE(nsDOMStringMap)

NS_INTERFACE_MAP_BEGIN(nsDOMStringMap)
  NS_INTERFACE_MAP_ENTRY(nsIDOMDOMStringMap)
  NS_INTERFACE_MAP_ENTRY(nsISupports)
  NS_INTERFACE_MAP_ENTRY_CONTENT_CLASSINFO(DOMStringMap)
NS_INTERFACE_MAP_END

// "fooBar" -> "data-foo-bar".  Like the HTML5 algorithm, a "-" in the
// property name followed by a lowercase ASCII letter is rejected: it would be
// ambiguous with the camelCase mapping.
static nsresult
PropNameToAttrName(const nsAString& aPropName, nsAString& aAttrName)
{
  const PRUnichar* cur = aPropName.BeginReading();
  const PRUnichar* end = aPropName.EndReading();

  if (cur == end)
    return NS_ERROR_DOM_SYNTAX_ERR;

  aAttrName.Truncate();
  aAttrName.AppendLiteral("data-");

  for (; cur < end; ++cur) {
    PRUnichar c = *cur;
    if (c >= 'A' && c <= 'Z') {
      aAttrName.Append(PRUnichar('-'));
      aAttrName.Append(PRUnichar(c - 'A' + 'a'));
    } else if (c == '-' && cur + 1 < end &&
               *(cur + 1) >= 'a' && *(cur + 1) <= 'z') {
      return NS_ERROR_DOM_SYNTAX_ERR;
    } else {
      aAttrName.Append(c);
    }
  }

  return NS_OK;
}

// "data-foo-bar" -> "fooBar" (the caller already checked the "data-" prefix).
static void
AttrNameToPropName(const nsAString& aAttrName, nsAString& aPropName)
{
  const PRUnichar* cur = aAttrName.BeginReading() + 5;
  const PRUnichar* end = aAttrName.EndReading();
  PRBool upperNext = PR_FALSE;

  aPropName.Truncate();

  for (; cur < end; ++cur) {
    PRUnichar c = *cur;
    if (c == '-') {
      upperNext = PR_TRUE;
      continue;
    }
    if (upperNext) {
      if (c >= 'a' && c <= 'z')
        c = PRUnichar(c - 'a' + 'A');
      upperNext = PR_FALSE;
    }
    aPropName.Append(c);
  }
}

static PRBool
IsDataAttrAtom(nsIAtom* aAtom)
{
  nsAutoString name;
  aAtom->ToString(name);
  return name.Length() > 5 && name.CharAt(0) == 'd' && name.CharAt(1) == 'a' &&
         name.CharAt(2) == 't' && name.CharAt(3) == 'a' && name.CharAt(4) == '-';
}

nsresult
nsDOMStringMap::AttrAtomForPropName(const nsAString& aPropName,
                                    nsIAtom** aAttr)
{
  *aAttr = nsnull;

  if (!mElement)
    return NS_ERROR_NOT_AVAILABLE;

  nsAutoString attrName;
  nsresult rv = PropNameToAttrName(aPropName, attrName);
  NS_ENSURE_SUCCESS(rv, rv);

  nsCOMPtr<nsIAtom> atom = do_GetAtom(attrName);
  NS_ENSURE_TRUE(atom, NS_ERROR_OUT_OF_MEMORY);

  NS_ADDREF(*aAttr = atom.get());
  return NS_OK;
}


NS_IMETHODIMP
nsDOMStringMap::HasDataAttr(const nsAString& aPropName, PRBool* aResult)
{
  NS_ENSURE_ARG_POINTER(aResult);
  *aResult = PR_FALSE;

  nsCOMPtr<nsIAtom> attr;
  nsresult rv = AttrAtomForPropName(aPropName, getter_AddRefs(attr));
  NS_ENSURE_SUCCESS(rv, rv);

  *aResult = mElement->HasAttr(kNameSpaceID_None, attr);
  return NS_OK;
}

NS_IMETHODIMP
nsDOMStringMap::GetDataAttr(const nsAString& aPropName, nsAString& aResult)
{
  aResult.Truncate();

  nsCOMPtr<nsIAtom> attr;
  nsresult rv = AttrAtomForPropName(aPropName, getter_AddRefs(attr));
  NS_ENSURE_SUCCESS(rv, rv);

  rv = mElement->GetAttr(kNameSpaceID_None, attr, aResult);
  if (rv == NS_CONTENT_ATTR_NOT_THERE) {
    aResult.Truncate();
  }

  return NS_OK;
}

NS_IMETHODIMP
nsDOMStringMap::SetDataAttr(const nsAString& aPropName, const nsAString& aValue)
{
  nsCOMPtr<nsIAtom> attr;
  nsresult rv = AttrAtomForPropName(aPropName, getter_AddRefs(attr));
  NS_ENSURE_SUCCESS(rv, rv);

  return mElement->SetAttr(kNameSpaceID_None, attr, nsnull, aValue, PR_TRUE);
}

NS_IMETHODIMP
nsDOMStringMap::RemoveDataAttr(const nsAString& aPropName)
{
  nsCOMPtr<nsIAtom> attr;
  nsresult rv = AttrAtomForPropName(aPropName, getter_AddRefs(attr));
  NS_ENSURE_SUCCESS(rv, rv);

  if (!mElement->HasAttr(kNameSpaceID_None, attr))
    return NS_OK;

  return mElement->UnsetAttr(kNameSpaceID_None, attr, PR_TRUE);
}

NS_IMETHODIMP
nsDOMStringMap::GetDataAttrCount(PRUint32* aCount)
{
  NS_ENSURE_ARG_POINTER(aCount);
  *aCount = 0;

  if (!mElement)
    return NS_ERROR_NOT_AVAILABLE;

  PRUint32 attrCount = mElement->GetAttrCount();
  PRUint32 dataCount = 0;

  for (PRUint32 i = 0; i < attrCount; i++) {
    PRInt32 nsid;
    nsIAtom* name = nsnull;
    nsIAtom* prefix = nsnull;
    if (NS_FAILED(mElement->GetAttrNameAt(i, &nsid, &name, &prefix)) || !name)
      continue;
    if (nsid == kNameSpaceID_None && IsDataAttrAtom(name))
      dataCount++;
  }

  *aCount = dataCount;
  return NS_OK;
}

NS_IMETHODIMP
nsDOMStringMap::GetDataAttrNameAt(PRUint32 aIndex, nsAString& aResult)
{
  aResult.Truncate();

  if (!mElement)
    return NS_ERROR_NOT_AVAILABLE;

  PRUint32 attrCount = mElement->GetAttrCount();
  PRUint32 n = 0;

  for (PRUint32 i = 0; i < attrCount; i++) {
    PRInt32 nsid;
    nsIAtom* name = nsnull;
    nsIAtom* prefix = nsnull;
    if (NS_FAILED(mElement->GetAttrNameAt(i, &nsid, &name, &prefix)) || !name)
      continue;
    if (nsid != kNameSpaceID_None || !IsDataAttrAtom(name))
      continue;

    if (n == aIndex) {
      nsAutoString attrName;
      name->ToString(attrName);
      AttrNameToPropName(attrName, aResult);
      return NS_OK;
    }
    n++;
  }

  return NS_OK;
}
