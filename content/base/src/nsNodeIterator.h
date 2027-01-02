/* -*- Mode: C++; tab-width: 2; indent-tabs-mode: nil; c-basic-offset: 2 -*- */
/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. */

#ifndef nsNodeIterator_h___
#define nsNodeIterator_h___

#include "nsIDOMNode.h"
#include "nsIDOMNodeIterator.h"
#include "nsIDOMNodeFilter.h"
#include "nsIDOMGCParticipant.h"
#include "nsStubDocumentObserver.h"
#include "nsCOMPtr.h"
#include "nsJSUtils.h"

/**
 * DOM Level 2 NodeIterator. It follows removals from its document, so that
 * the position stays inside the tree below the root.
 */
class nsNodeIterator : public nsIDOMNodeIterator,
                       public nsIDOMGCParticipant,
                       public nsStubDocumentObserver
{
public:
  NS_DECL_ISUPPORTS
  NS_DECL_NSIDOMNODEITERATOR

  // nsIDOMGCParticipant
  virtual nsIDOMGCParticipant* GetSCCIndex();
  virtual void AppendReachableList(nsCOMArray<nsIDOMGCParticipant>& aArray);

  // nsIDocumentObserver
  virtual void ContentRemoved(nsIDocument* aDocument, nsIContent* aContainer,
                              nsIContent* aChild, PRInt32 aIndexInContainer);
  virtual void DocumentWillBeDestroyed(nsIDocument* aDocument);

  nsNodeIterator(nsIDOMNode* aRoot, PRUint32 aWhatToShow,
                 nsIDOMNodeFilter* aFilter, PRBool aExpandEntityReferences);
  virtual ~nsNodeIterator();

private:
  // a position between two nodes: just before or just after mNode
  struct Position {
    nsCOMPtr<nsIDOMNode> mNode;
    PRBool mBefore;
  };

  nsresult Step(PRBool aForward, nsIDOMNode** aResult);
  PRBool Move(Position& aPosition, PRBool aForward);
  void Adjust(Position& aPosition, nsIDOMNode* aParent, nsIDOMNode* aRemoved,
              PRInt32 aIndex);
  void StopObserving();

  nsCOMPtr<nsIDOMNode> mRoot;
  PRUint32 mWhatToShow;
  nsMarkedJSFunctionHolder<nsIDOMNodeFilter> mFilter;
  PRBool mExpandEntityReferences;
  nsIDocument* mDocument;   // the document we observe, not owned
  Position mReference;      // where the iterator is
  Position mWorking;        // the candidate while the filter runs
  PRBool mDetached;
  PRBool mActive;           // inside the filter
};

nsresult NS_NewNodeIterator(nsIDOMNode* aRoot, PRUint32 aWhatToShow,
                            nsIDOMNodeFilter* aFilter,
                            PRBool aEntityReferenceExpansion,
                            nsIDOMNodeIterator** aResult);

#endif
