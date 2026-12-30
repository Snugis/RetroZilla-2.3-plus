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

#ifndef nsDOMTokenList_h___
#define nsDOMTokenList_h___

#include "nsIDOMDOMTokenList.h"
#include "nsIContent.h"
#include "nsIAtom.h"
#include "nsCOMPtr.h"

/**
 * Element.classList (HTML 5 DOMTokenList) backed by an attribute of an
 * element, normally the "class" attribute.
 */
class nsDOMTokenList : public nsIDOMDOMTokenList
{
public:
  nsDOMTokenList(nsIContent* aElement, nsIAtom* aAttr);
  virtual ~nsDOMTokenList();

  NS_DECL_ISUPPORTS
  NS_DECL_NSIDOMDOMTOKENLIST

private:
  nsresult SetAttrValue(const nsAString& aValue);

  nsCOMPtr<nsIContent> mElement;
  nsCOMPtr<nsIAtom>    mAttr;
};

#endif /* nsDOMTokenList_h___ */
