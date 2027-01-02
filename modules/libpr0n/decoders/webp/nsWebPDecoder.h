/* -*- Mode: C++; tab-width: 2; indent-tabs-mode: nil; c-basic-offset: 2 -*- */
/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 1.1 / GPL 2.0 / LGPL 2.1. */

#ifndef nsWebPDecoder_h__
#define nsWebPDecoder_h__

#include "imgIDecoder.h"
#include "imgIContainer.h"
#include "imgIDecoderObserver.h"
#include "gfxIImageFrame.h"
#include "imgILoad.h"
#include "nsCOMPtr.h"

#define NS_WEBPDECODER_CID \
{ /* 8f1d6a2e-5b0c-4c8e-9a57-2d3e71b4c9a6 */         \
     0x8f1d6a2e,                                     \
     0x5b0c,                                         \
     0x4c8e,                                         \
    {0x9a, 0x57, 0x2d, 0x3e, 0x71, 0xb4, 0xc9, 0xa6} \
}

// The compressed file is collected in memory and decoded once it is complete.
// An animation is played by the GIF image container: the decoder composes
// every frame at the size of the whole canvas itself.
class nsWebPDecoder : public imgIDecoder
{
public:
  NS_DECL_ISUPPORTS
  NS_DECL_IMGIDECODER

  nsWebPDecoder();
  virtual ~nsWebPDecoder();

  nsresult Append(const char *aData, PRUint32 aCount);

private:
  nsresult ReadHeader();
  nsresult DecodeImage();
  nsresult DecodeAnimation();
  nsresult AddFrame(const PRUint8 *aBGRA, PRBool aAlpha, PRInt32 aTimeout);

  nsCOMPtr<imgIContainer> mImage;
  nsCOMPtr<gfxIImageFrame> mFrame;
  nsCOMPtr<imgILoad> mImageLoad;
  nsCOMPtr<imgIDecoderObserver> mObserver;

  PRUint8 *mData;
  PRUint32 mLength, mCapacity;
  PRInt32 mWidth, mHeight;       // 0 until the header has been read
  PRUint32 mFrameCount;          // frames handed to the container
  PRPackedBool mHasAlpha, mIsAnimated, mDone, mError;
};

#endif // nsWebPDecoder_h__
