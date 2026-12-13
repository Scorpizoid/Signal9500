// SignalImage.cpp
// Decodes a photo from the bridge (a small baseline JPEG) into a bitmap with the
// phone's own image decoder, without blocking the UI.

#include <eikenv.h>
#include <fbs.h>
#include <imageconversion.h>

#include "Signal.h"

CSignalImage::CSignalImage(MImageObserver& aObserver)
    : CActive(EPriorityStandard), iObserver(aObserver)
    {
    CActiveScheduler::Add(this);
    }

CSignalImage::~CSignalImage()
    {
    Reset();
    }

void CSignalImage::Reset()
    {
    Cancel();
    delete iDecoder;
    iDecoder = NULL;
    delete iJpeg;
    iJpeg = NULL;
    delete iBitmap;
    iBitmap = NULL;
    iReady = EFalse;
    }

void CSignalImage::DecodeL(HBufC8* aJpeg)
    {
    Reset();
    iJpeg = aJpeg;
    iDecoder = CImageDecoder::DataNewL(CEikonEnv::Static()->FsSession(), *iJpeg);
    TSize size = iDecoder->FrameInfo(0).iOverallSizeInPixels;
    if (size.iWidth <= 0 || size.iHeight <= 0)
        User::Leave(KErrCorrupt);
    iBitmap = new(ELeave) CFbsBitmap;
    User::LeaveIfError(iBitmap->Create(size, EColor64K));     // the 9500's own screen mode
    iDecoder->Convert(&iStatus, *iBitmap);
    SetActive();
    }

void CSignalImage::RunL()
    {
    TInt err = iStatus.Int();
    delete iDecoder;        // done with the JPEG
    iDecoder = NULL;
    delete iJpeg;
    iJpeg = NULL;
    if (err == KErrNone)
        iReady = ETrue;
    else
        {
        delete iBitmap;
        iBitmap = NULL;
        }
    iObserver.ImageDecodedL(err);
    }

void CSignalImage::DoCancel()
    {
    if (iDecoder)
        iDecoder->Cancel();
    }

TInt CSignalImage::RunError(TInt aError)
    {
    TRAPD(ignore, iObserver.ImageDecodedL(aError));
    (void)ignore;
    return KErrNone;
    }
