/* -*- Mode: C++; tab-width: 2; indent-tabs-mode: nil; c-basic-offset: 2 -*- */
/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. */

#include "nsNodeIterator.h"

#include "nsIContent.h"
#include "nsIDocument.h"
#include "nsIDOMDocument.h"
#include "nsIDOMNodeList.h"
#include "nsContentUtils.h"
#include "nsDOMError.h"

static already_AddRefed<nsIDOMNode>
ParentOf(nsIDOMNode* aNode)
{
  nsIDOMNode* node = nsnull;
  aNode->GetParentNode(&node);
  return node;
}

static PRBool
IsAncestorOrSelf(nsIDOMNode* aAncestor, nsIDOMNode* aNode)
{
  nsCOMPtr<nsIDOMNode> node(aNode);
  while (node) {
    if (node == aAncestor)
      return PR_TRUE;
    node = ParentOf(node);
  }
  return PR_FALSE;
}

// the last node of the subtree of aNode in document order
static void
LastDescendant(nsCOMPtr<nsIDOMNode>& aNode)
{
  nsCOMPtr<nsIDOMNode> child;
  aNode->GetLastChild(getter_AddRefs(child));
  while (child) {
    aNode = child;
    aNode->GetLastChild(getter_AddRefs(child));
  }
}

// the first node after the subtree of aNode that is still below aRoot
static already_AddRefed<nsIDOMNode>
FollowingNode(nsIDOMNode* aNode, nsIDOMNode* aRoot)
{
  nsCOMPtr<nsIDOMNode> node(aNode);
  while (node && node != aRoot) {
    nsIDOMNode* sibling = nsnull;
    node->GetNextSibling(&sibling);
    if (sibling)
      return sibling;
    node = ParentOf(node);
  }
  return nsnull;
}

nsresult
NS_NewNodeIterator(nsIDOMNode* aRoot, PRUint32 aWhatToShow,
                   nsIDOMNodeFilter* aFilter,
                   PRBool aEntityReferenceExpansion,
                   nsIDOMNodeIterator** aResult)
{
  nsNodeIterator* iterator =
    new nsNodeIterator(aRoot, aWhatToShow, aFilter, aEntityReferenceExpansion);
  NS_ENSURE_TRUE(iterator, NS_ERROR_OUT_OF_MEMORY);
  NS_ADDREF(*aResult = iterator);
  return NS_OK;
}

nsNodeIterator::nsNodeIterator(nsIDOMNode* aRoot, PRUint32 aWhatToShow,
                               nsIDOMNodeFilter* aFilter,
                               PRBool aExpandEntityReferences)
  : mRoot(aRoot),
    mWhatToShow(aWhatToShow),
    mExpandEntityReferences(aExpandEntityReferences),
    mDocument(nsnull),
    mDetached(PR_FALSE),
    mActive(PR_FALSE)
{
  mFilter.Set(aFilter, this);
  mReference.mNode = aRoot;
  mReference.mBefore = PR_TRUE;
  mWorking.mBefore = PR_TRUE;

  nsCOMPtr<nsIDocument> doc(do_QueryInterface(aRoot));
  if (!doc) {
    nsCOMPtr<nsIDOMDocument> owner;
    aRoot->GetOwnerDocument(getter_AddRefs(owner));
    doc = do_QueryInterface(owner);
  }
  if (doc) {
    mDocument = doc;
    mDocument->AddObserver(this);
  }
}

nsNodeIterator::~nsNodeIterator()
{
  StopObserving();
}

void
nsNodeIterator::StopObserving()
{
  if (mDocument) {
    mDocument->RemoveObserver(this);
    mDocument = nsnull;
  }
}

NS_INTERFACE_MAP_BEGIN(nsNodeIterator)
  NS_INTERFACE_MAP_ENTRY(nsIDOMNodeIterator)
  NS_INTERFACE_MAP_ENTRY(nsIDOMGCParticipant)
  NS_INTERFACE_MAP_ENTRY(nsIDocumentObserver)
  NS_INTERFACE_MAP_ENTRY_AMBIGUOUS(nsISupports, nsIDOMNodeIterator)
  NS_INTERFACE_MAP_ENTRY_CONTENT_CLASSINFO(NodeIterator)
NS_INTERFACE_MAP_END

NS_IMPL_ADDREF(nsNodeIterator)
NS_IMPL_RELEASE(nsNodeIterator)

NS_IMETHODIMP
nsNodeIterator::GetRoot(nsIDOMNode** aRoot)
{
  NS_ADDREF(*aRoot = mRoot);
  return NS_OK;
}

NS_IMETHODIMP
nsNodeIterator::GetWhatToShow(PRUint32* aWhatToShow)
{
  *aWhatToShow = mWhatToShow;
  return NS_OK;
}

NS_IMETHODIMP
nsNodeIterator::GetFilter(nsIDOMNodeFilter** aFilter)
{
  nsCOMPtr<nsIDOMNodeFilter> filter = mFilter.Get();
  filter.swap((*aFilter = nsnull));
  return NS_OK;
}

NS_IMETHODIMP
nsNodeIterator::GetExpandEntityReferences(PRBool* aExpand)
{
  *aExpand = mExpandEntityReferences;
  return NS_OK;
}

NS_IMETHODIMP
nsNodeIterator::NextNode(nsIDOMNode** aResult)
{
  return Step(PR_TRUE, aResult);
}

NS_IMETHODIMP
nsNodeIterator::PreviousNode(nsIDOMNode** aResult)
{
  return Step(PR_FALSE, aResult);
}

NS_IMETHODIMP
nsNodeIterator::Detach()
{
  mDetached = PR_TRUE;
  StopObserving();
  return NS_OK;
}

nsresult
nsNodeIterator::Step(PRBool aForward, nsIDOMNode** aResult)
{
  *aResult = nsnull;
  // a filter must not move the iterator it is filtering for
  if (mDetached || mActive)
    return NS_ERROR_DOM_INVALID_STATE_ERR;

  nsresult rv = NS_OK;
  mWorking = mReference;
  while (Move(mWorking, aForward)) {
    nsCOMPtr<nsIDOMNode> node = mWorking.mNode;

    PRUint16 type;
    node->GetNodeType(&type);
    if (type <= 12 && !((1 << (type - 1)) & mWhatToShow))
      continue;

    PRInt16 verdict = nsIDOMNodeFilter::FILTER_ACCEPT;
    nsCOMPtr<nsIDOMNodeFilter> filter = mFilter.Get();
    if (filter) {
      mActive = PR_TRUE;
      rv = filter->AcceptNode(node, &verdict);
      mActive = PR_FALSE;
      if (NS_FAILED(rv))
        break;
    }
    if (verdict == nsIDOMNodeFilter::FILTER_ACCEPT) {
      mReference = mWorking;
      NS_ADDREF(*aResult = node);
      break;
    }
  }
  mWorking.mNode = nsnull;
  return rv;
}

PRBool
nsNodeIterator::Move(Position& aPosition, PRBool aForward)
{
  // crossing the node the position is next to yields that node
  if (aPosition.mBefore == aForward) {
    aPosition.mBefore = !aForward;
    return PR_TRUE;
  }

  nsCOMPtr<nsIDOMNode> node;
  if (aForward) {
    aPosition.mNode->GetFirstChild(getter_AddRefs(node));
    if (!node)
      node = FollowingNode(aPosition.mNode, mRoot);
  }
  else if (aPosition.mNode != mRoot) {
    aPosition.mNode->GetPreviousSibling(getter_AddRefs(node));
    if (node)
      LastDescendant(node);
    else
      node = ParentOf(aPosition.mNode);
  }
  if (!node)
    return PR_FALSE;
  aPosition.mNode = node;
  return PR_TRUE;
}

// aRemoved has just been taken out of aParent, where it was child aIndex
void
nsNodeIterator::Adjust(Position& aPosition, nsIDOMNode* aParent,
                       nsIDOMNode* aRemoved, PRInt32 aIndex)
{
  if (!aPosition.mNode || !IsAncestorOrSelf(aRemoved, aPosition.mNode))
    return;

  nsCOMPtr<nsIDOMNodeList> children;
  aParent->GetChildNodes(getter_AddRefs(children));
  if (!children)
    return;

  if (aPosition.mBefore) {
    // move to what now follows the removed subtree
    nsCOMPtr<nsIDOMNode> next;
    children->Item(aIndex, getter_AddRefs(next));
    if (!next)
      next = FollowingNode(aParent, mRoot);
    if (next) {
      aPosition.mNode = next;
      return;
    }
    aPosition.mBefore = PR_FALSE;
  }

  nsCOMPtr<nsIDOMNode> previous;
  if (aIndex > 0)
    children->Item(aIndex - 1, getter_AddRefs(previous));
  if (previous)
    LastDescendant(previous);
  else
    previous = aParent;
  aPosition.mNode = previous;
}

void
nsNodeIterator::ContentRemoved(nsIDocument* aDocument, nsIContent* aContainer,
                               nsIContent* aChild, PRInt32 aIndexInContainer)
{
  nsCOMPtr<nsIDOMNode> parent;
  if (aContainer)
    parent = do_QueryInterface(aContainer);
  else
    parent = do_QueryInterface(aDocument);
  nsCOMPtr<nsIDOMNode> removed(do_QueryInterface(aChild));

  // only removals strictly inside the tree of the root matter
  if (!parent || !removed || !IsAncestorOrSelf(mRoot, parent))
    return;

  Adjust(mReference, parent, removed, aIndexInContainer);
  Adjust(mWorking, parent, removed, aIndexInContainer);
}

void
nsNodeIterator::DocumentWillBeDestroyed(nsIDocument* aDocument)
{
  mDocument = nsnull;
}

/* virtual */ nsIDOMGCParticipant*
nsNodeIterator::GetSCCIndex()
{
  return this;
}

/* virtual */ void
nsNodeIterator::AppendReachableList(nsCOMArray<nsIDOMGCParticipant>& aArray)
{
  nsCOMPtr<nsIDOMGCParticipant> gcp = do_QueryInterface(mRoot);
  if (gcp)
    aArray.AppendObject(gcp);

  gcp = do_QueryInterface(mReference.mNode);
  if (gcp)
    aArray.AppendObject(gcp);
}
