/* -*- Mode: C++; tab-width: 2; indent-tabs-mode: nil; c-basic-offset: 2 -*- */
/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 1.1 / GPL 2.0 / LGPL 2.1. */

#include "nsWebPDecoder.h"

#include "nsMemory.h"
#include "nsRect.h"
#include "nsIComponentManager.h"
#include "nsIInputStream.h"

#include <string.h>

#include "src/webp/decode.h"
#include "src/webp/demux.h"

// Limits against absurd files: 64 MB of input, 32 megapixels of output.
#define WEBP_MAX_FILE_SIZE  (64 * 1024 * 1024)
#define WEBP_MAX_PIXELS     (32 * 1024 * 1024)

NS_IMPL_ISUPPORTS1(nsWebPDecoder, imgIDecoder)

nsWebPDecoder::nsWebPDecoder() :
  mData(nsnull), mLength(0), mCapacity(0), mWidth(0), mHeight(0),
  mHasAlpha(PR_FALSE), mIsAnimated(PR_FALSE), mDone(PR_FALSE),
  mError(PR_FALSE)
{
}

nsWebPDecoder::~nsWebPDecoder()
{
  if (mData)
    nsMemory::Free(mData);
}

NS_IMETHODIMP nsWebPDecoder::Init(imgILoad *aLoad)
{
  mImageLoad = aLoad;
  mObserver = do_QueryInterface(aLoad);
  return NS_OK;
}

NS_IMETHODIMP nsWebPDecoder::Close()
{
  // Still not decoded: the file is shorter than its header says.
  if (!mDone && !mError && mWidth && NS_FAILED(DecodeImage()) && mObserver)
    mObserver->OnStopDecode(nsnull, NS_ERROR_FAILURE, nsnull);

  if (mData) {
    nsMemory::Free(mData);
    mData = nsnull;
    mLength = mCapacity = 0;
  }
  mImage = nsnull;
  mFrame = nsnull;
  mImageLoad = nsnull;
  mObserver = nsnull;
  return NS_OK;
}

NS_IMETHODIMP nsWebPDecoder::Flush()
{
  return NS_OK;
}

nsresult nsWebPDecoder::Append(const char *aData, PRUint32 aCount)
{
  if (mDone)
    return NS_OK;   // trailing bytes

  if (aCount > WEBP_MAX_FILE_SIZE - mLength)
    return NS_ERROR_FAILURE;

  if (mLength + aCount > mCapacity) {
    PRUint32 capacity = mCapacity ? mCapacity * 2 : 16384;
    if (capacity < mLength + aCount)
      capacity = mLength + aCount;
    PRUint8 *data = NS_STATIC_CAST(PRUint8*, nsMemory::Alloc(capacity));
    if (!data)
      return NS_ERROR_OUT_OF_MEMORY;
    if (mData) {
      memcpy(data, mData, mLength);
      nsMemory::Free(mData);
    }
    mData = data;
    mCapacity = capacity;
  }

  memcpy(mData + mLength, aData, aCount);
  mLength += aCount;

  if (!mWidth) {
    nsresult rv = ReadHeader();
    if (NS_FAILED(rv))
      return rv;
  }

  if (mWidth) {
    // bytes 4..7: size of everything after the first eight bytes
    PRUint32 size = mData[4] | (mData[5] << 8) | (mData[6] << 16) |
                    (PRUint32(mData[7]) << 24);
    if (mLength >= 8 && mLength - 8 >= size)
      return DecodeImage();
  }

  return NS_OK;
}

// Once enough of the file is here, create the container so that layout learns
// the size of the image.
nsresult nsWebPDecoder::ReadHeader()
{
  if (mLength < 12)
    return NS_OK;
  if (memcmp(mData, "RIFF", 4) || memcmp(mData + 8, "WEBP", 4))
    return NS_ERROR_FAILURE;

  WebPBitstreamFeatures features;
  VP8StatusCode status = WebPGetFeatures(mData, mLength, &features);
  if (status == VP8_STATUS_NOT_ENOUGH_DATA)
    return NS_OK;
  if (status != VP8_STATUS_OK || features.width <= 0 || features.height <= 0 ||
      features.width > WEBP_MAX_PIXELS / features.height)
    return NS_ERROR_FAILURE;

  mWidth = features.width;
  mHeight = features.height;
  mIsAnimated = features.has_animation != 0;
  // a frame of an animation need not cover the whole canvas
  mHasAlpha = features.has_alpha != 0 || mIsAnimated;

  if (mObserver)
    mObserver->OnStartDecode(nsnull);

  nsresult rv;
  mImage = do_CreateInstance("@mozilla.org/image/container;1", &rv);
  if (NS_FAILED(rv))
    return rv;
  mImageLoad->SetImage(mImage);
  mImage->Init(mWidth, mHeight, mObserver);

  if (mObserver)
    mObserver->OnStartContainer(nsnull, mImage);

  return NS_OK;
}

// Fill aBGRA (mWidth * mHeight * 4 bytes, already zeroed).
nsresult nsWebPDecoder::DecodePixels(PRUint8 *aBGRA)
{
  int stride = mWidth * 4;
  size_t size = size_t(stride) * mHeight;

  if (!mIsAnimated) {
    return WebPDecodeBGRAInto(mData, mLength, aBGRA, size, stride)
           ? NS_OK : NS_ERROR_FAILURE;
  }

  WebPData data;
  data.bytes = mData;
  data.size = mLength;
  WebPDemuxer *demux = WebPDemux(&data);
  if (!demux)
    return NS_ERROR_FAILURE;

  nsresult rv = NS_ERROR_FAILURE;
  WebPIterator frame;
  if (WebPDemuxGetFrame(demux, 1, &frame)) {
    if (frame.x_offset >= 0 && frame.y_offset >= 0 &&
        frame.width > 0 && frame.width <= mWidth - frame.x_offset &&
        frame.height > 0 && frame.height <= mHeight - frame.y_offset) {
      size_t skip = size_t(frame.y_offset) * stride + frame.x_offset * 4;
      if (WebPDecodeBGRAInto(frame.fragment.bytes, frame.fragment.size,
                             aBGRA + skip, size - skip, stride))
        rv = NS_OK;
    }
    WebPDemuxReleaseIterator(&frame);
  }
  WebPDemuxDelete(demux);
  return rv;
}

nsresult nsWebPDecoder::DecodeImage()
{
  // one attempt only, whatever happens
  mDone = PR_TRUE;

  PRUint32 stride = mWidth * 4;
  PRUint8 *pixels = NS_STATIC_CAST(PRUint8*, nsMemory::Alloc(stride * mHeight));
  if (!pixels)
    return NS_ERROR_OUT_OF_MEMORY;
  memset(pixels, 0, stride * mHeight);

  nsresult rv = DecodePixels(pixels);

  gfx_format format = gfxIFormats::RGB;
  if (mHasAlpha)
    mImage->GetPreferredAlphaChannelFormat(&format);
#if defined(XP_WIN) || defined(XP_OS2) || defined(XP_BEOS) || defined(MOZ_WIDGET_PHOTON)
  format += 1;  // RGB to BGR, which is what libwebp wrote
#endif

  if (NS_SUCCEEDED(rv)) {
    mFrame = do_CreateInstance("@mozilla.org/gfx/image/frame;2", &rv);
  }
  if (NS_SUCCEEDED(rv)) {
    rv = mFrame->Init(0, 0, mWidth, mHeight, format, 24);
  }

  PRUint32 bpr = 0, abpr = 0;
  PRUint8 *color = nsnull, *alpha = nsnull;
  if (NS_SUCCEEDED(rv)) {
    mFrame->GetImageBytesPerRow(&bpr);
    color = NS_STATIC_CAST(PRUint8*, nsMemory::Alloc(bpr));
    if (mHasAlpha) {
      mFrame->GetAlphaBytesPerRow(&abpr);
      alpha = NS_STATIC_CAST(PRUint8*, nsMemory::Alloc(abpr));
    }
    if (!color || (mHasAlpha && !alpha))
      rv = NS_ERROR_OUT_OF_MEMORY;
  }

  if (NS_SUCCEEDED(rv)) {
    mImage->AppendFrame(mFrame);
    if (mObserver)
      mObserver->OnStartFrame(nsnull, mFrame);

    for (PRInt32 y = 0; y < mHeight; ++y) {
      const PRUint8 *line = pixels + y * stride;
      for (PRInt32 x = 0; x < mWidth; ++x, line += 4) {
        color[3 * x] = line[0];
        color[3 * x + 1] = line[1];
        color[3 * x + 2] = line[2];
        if (alpha)
          alpha[x] = line[3];
      }
      if (alpha)
        mFrame->SetAlphaData(alpha, abpr, y * abpr);
      mFrame->SetImageData(color, bpr, y * bpr);
    }

    if (mObserver) {
      nsIntRect r(0, 0, mWidth, mHeight);
      mObserver->OnDataAvailable(nsnull, mFrame, &r);
      mObserver->OnStopFrame(nsnull, mFrame);
      mObserver->OnStopContainer(nsnull, mImage);
      mObserver->OnStopDecode(nsnull, NS_OK, nsnull);
    }
    mFrame->SetMutable(PR_FALSE);
  }

  if (color)
    nsMemory::Free(color);
  if (alpha)
    nsMemory::Free(alpha);
  nsMemory::Free(pixels);
  return rv;
}

static NS_METHOD ReadDataOut(nsIInputStream *aStream, void *aClosure,
                             const char *aSegment, PRUint32 aToOffset,
                             PRUint32 aCount, PRUint32 *aWriteCount)
{
  nsWebPDecoder *decoder = NS_STATIC_CAST(nsWebPDecoder*, aClosure);
  nsresult rv = decoder->Append(aSegment, aCount);
  *aWriteCount = NS_SUCCEEDED(rv) ? aCount : 0;
  return rv;
}

NS_IMETHODIMP nsWebPDecoder::WriteFrom(nsIInputStream *aStream,
                                       PRUint32 aCount, PRUint32 *aRetval)
{
  *aRetval = 0;
  if (mError)
    return NS_ERROR_FAILURE;

  // ReadSegments does not report what the callback returned, so remember it.
  nsresult rv = aStream->ReadSegments(ReadDataOut, this, aCount, aRetval);
  if (NS_FAILED(rv) || *aRetval < aCount) {
    mError = PR_TRUE;
    return NS_ERROR_FAILURE;
  }
  return NS_OK;
}
