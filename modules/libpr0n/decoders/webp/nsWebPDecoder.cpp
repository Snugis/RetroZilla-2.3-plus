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
// All frames of an animation stay in memory. Above this, show only the first.
#define WEBP_MAX_ANIM_PIXELS  (16 * 1024 * 1024)
// As for GIF: very short frame durations are meant as "no particular speed".
#define WEBP_MIN_DURATION   10
#define WEBP_DEFAULT_DURATION 100
// frame disposal of imgContainerGIF: the next frame replaces this one
#define DISPOSE_CLEAR_FRAME 2

NS_IMPL_ISUPPORTS1(nsWebPDecoder, imgIDecoder)

nsWebPDecoder::nsWebPDecoder() :
  mData(nsnull), mLength(0), mCapacity(0), mWidth(0), mHeight(0),
  mFrameCount(0),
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
  mHasAlpha = features.has_alpha != 0;

  if (mObserver)
    mObserver->OnStartDecode(nsnull);

  nsresult rv;
  mImage = do_CreateInstance(mIsAnimated
             ? "@mozilla.org/image/container;1?type=image/gif"
             : "@mozilla.org/image/container;1", &rv);
  if (NS_FAILED(rv))
    return rv;
  mImageLoad->SetImage(mImage);
  mImage->Init(mWidth, mHeight, mObserver);

  if (mObserver)
    mObserver->OnStartContainer(nsnull, mImage);

  return NS_OK;
}

// Draw a frame of an animation over the canvas, both with straight alpha.
static void BlendRow(PRUint8 *aDest, const PRUint8 *aSource, PRInt32 aWidth)
{
  for (PRInt32 x = 0; x < aWidth; ++x, aDest += 4, aSource += 4) {
    PRUint32 sa = aSource[3];
    if (sa == 255) {
      memcpy(aDest, aSource, 4);
    } else if (sa) {
      PRUint32 da = aDest[3] * (255 - sa) / 255;
      PRUint32 a = sa + da;
      for (PRInt32 c = 0; c < 3; ++c)
        aDest[c] = (aSource[c] * sa + aDest[c] * da + a / 2) / a;
      aDest[3] = a;
    }
  }
}

// Hand one picture of the size of the canvas to the container.
nsresult nsWebPDecoder::AddFrame(const PRUint8 *aBGRA, PRBool aAlpha,
                                 PRInt32 aTimeout)
{
  gfx_format format = aAlpha ? gfxIFormats::RGB_A8 : gfxIFormats::RGB;
#if defined(XP_WIN) || defined(XP_OS2) || defined(XP_BEOS) || defined(MOZ_WIDGET_PHOTON)
  format += 1;  // RGB to BGR, which is what libwebp wrote
#endif

  nsresult rv;
  nsCOMPtr<gfxIImageFrame> frame =
    do_CreateInstance("@mozilla.org/gfx/image/frame;2", &rv);
  if (NS_FAILED(rv))
    return rv;
  rv = frame->Init(0, 0, mWidth, mHeight, format, 24);
  if (NS_FAILED(rv))
    return rv;

  PRUint32 bpr = 0, abpr = 0;
  PRUint8 *color, *alpha = nsnull;
  frame->GetImageBytesPerRow(&bpr);
  color = NS_STATIC_CAST(PRUint8*, nsMemory::Alloc(bpr));
  if (aAlpha) {
    frame->GetAlphaBytesPerRow(&abpr);
    alpha = NS_STATIC_CAST(PRUint8*, nsMemory::Alloc(abpr));
  }
  if (!color || (aAlpha && !alpha)) {
    if (color)
      nsMemory::Free(color);
    return NS_ERROR_OUT_OF_MEMORY;
  }

  if (mIsAnimated) {
    // the container looks at these as soon as it has the frame
    frame->SetTimeout(aTimeout);
    frame->SetFrameDisposalMethod(DISPOSE_CLEAR_FRAME);
  }
  mImage->AppendFrame(frame);
  mFrame = frame;
  ++mFrameCount;
  if (mObserver)
    mObserver->OnStartFrame(nsnull, frame);

  for (PRInt32 y = 0; y < mHeight; ++y) {
    const PRUint8 *line = aBGRA + y * mWidth * 4;
    for (PRInt32 x = 0; x < mWidth; ++x, line += 4) {
      color[3 * x] = line[0];
      color[3 * x + 1] = line[1];
      color[3 * x + 2] = line[2];
      if (alpha)
        alpha[x] = line[3];
    }
    if (alpha)
      frame->SetAlphaData(alpha, abpr, y * abpr);
    frame->SetImageData(color, bpr, y * bpr);
  }

  if (mIsAnimated)
    mImage->EndFrameDecode(mFrameCount, aTimeout);
  if (mObserver) {
    nsIntRect r(0, 0, mWidth, mHeight);
    mObserver->OnDataAvailable(nsnull, frame, &r);
    mObserver->OnStopFrame(nsnull, frame);
  }

  nsMemory::Free(color);
  if (alpha)
    nsMemory::Free(alpha);
  return NS_OK;
}

// Compose the frames one after the other on a transparent canvas, as browsers
// do (the background colour of the file is ignored).
nsresult nsWebPDecoder::DecodeAnimation()
{
  WebPData data;
  data.bytes = mData;
  data.size = mLength;
  WebPDemuxer *demux = WebPDemux(&data);
  if (!demux)
    return NS_ERROR_FAILURE;

  PRUint32 count = WebPDemuxGetI(demux, WEBP_FF_FRAME_COUNT);
  PRUint32 loops = WebPDemuxGetI(demux, WEBP_FF_LOOP_COUNT);
  if (count > 1 && count > PRUint32(WEBP_MAX_ANIM_PIXELS / (mWidth * mHeight)))
    count = 1;

  // the file counts how often to play (0: for ever), the container how often
  // to start again (-1: for ever)
  mImage->SetLoopCount(PRInt32(loops) - 1);

  PRUint32 stride = mWidth * 4;
  PRUint32 size = stride * mHeight;
  PRUint8 *canvas = NS_STATIC_CAST(PRUint8*, nsMemory::Alloc(size));
  nsresult rv = canvas ? NS_OK : NS_ERROR_OUT_OF_MEMORY;
  if (canvas)
    memset(canvas, 0, size);

  // area of the previous frame, if it is to be cleared before the next one
  nsIntRect clear(0, 0, 0, 0);

  for (PRUint32 n = 1; NS_SUCCEEDED(rv) && n <= count; ++n) {
    WebPIterator iter;
    if (!WebPDemuxGetFrame(demux, n, &iter)) {
      rv = NS_ERROR_FAILURE;
      break;
    }

    PRUint8 *pixels = nsnull;
    PRUint32 rowBytes = iter.width * 4;
    if (iter.x_offset >= 0 && iter.y_offset >= 0 &&
        iter.width > 0 && iter.width <= mWidth - iter.x_offset &&
        iter.height > 0 && iter.height <= mHeight - iter.y_offset) {
      pixels = NS_STATIC_CAST(PRUint8*,
                              nsMemory::Alloc(rowBytes * iter.height));
    }
    if (!pixels ||
        !WebPDecodeBGRAInto(iter.fragment.bytes, iter.fragment.size,
                            pixels, rowBytes * iter.height, rowBytes)) {
      rv = NS_ERROR_FAILURE;
    } else {
      PRInt32 y;
      for (y = clear.y; y < clear.y + clear.height; ++y)
        memset(canvas + y * stride + clear.x * 4, 0, clear.width * 4);

      for (y = 0; y < iter.height; ++y) {
        PRUint8 *dest = canvas + (iter.y_offset + y) * stride +
                        iter.x_offset * 4;
        if (iter.blend_method == WEBP_MUX_BLEND)
          BlendRow(dest, pixels + y * rowBytes, iter.width);
        else
          memcpy(dest, pixels + y * rowBytes, rowBytes);
      }

      if (iter.dispose_method == WEBP_MUX_DISPOSE_BACKGROUND)
        clear.SetRect(iter.x_offset, iter.y_offset, iter.width, iter.height);
      else
        clear.SetRect(0, 0, 0, 0);

      PRBool alpha = PR_FALSE;
      for (PRUint32 i = 3; i < size && !alpha; i += 4)
        alpha = canvas[i] != 255;

      PRInt32 timeout = iter.duration > WEBP_MIN_DURATION
                        ? iter.duration : WEBP_DEFAULT_DURATION;
      rv = AddFrame(canvas, alpha, timeout);
    }

    if (pixels)
      nsMemory::Free(pixels);
    WebPDemuxReleaseIterator(&iter);
  }

  if (canvas)
    nsMemory::Free(canvas);
  WebPDemuxDelete(demux);
  return rv;
}

nsresult nsWebPDecoder::DecodeImage()
{
  // one attempt only, whatever happens
  mDone = PR_TRUE;

  nsresult rv;
  if (mIsAnimated) {
    rv = DecodeAnimation();
    // a damaged later frame leaves the frames before it
    if (mFrameCount)
      rv = NS_OK;
  } else {
    PRUint32 stride = mWidth * 4;
    PRUint32 size = stride * mHeight;
    PRUint8 *pixels = NS_STATIC_CAST(PRUint8*, nsMemory::Alloc(size));
    if (!pixels)
      return NS_ERROR_OUT_OF_MEMORY;
    rv = WebPDecodeBGRAInto(mData, mLength, pixels, size, stride)
         ? AddFrame(pixels, mHasAlpha, 0) : NS_ERROR_FAILURE;
    nsMemory::Free(pixels);
  }

  if (NS_SUCCEEDED(rv)) {
    mImage->DecodingComplete();
    if (mObserver) {
      mObserver->OnStopContainer(nsnull, mImage);
      mObserver->OnStopDecode(nsnull, NS_OK, nsnull);
    }
    // an animation is not optimized
    if (!mIsAnimated)
      mFrame->SetMutable(PR_FALSE);
  }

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
