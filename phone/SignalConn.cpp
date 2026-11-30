// SignalConn.cpp
// Connection to the bridge: access point, TCP, the SIG1 handshake and
// ChaCha20-Poly1305 frames (see ..\PROTOCOL.txt).

#include <utf.h>
#include <e32math.h>

#include "Signal.h"
#include "signalcrypto.h"

const TInt KTickUs = 15000000;          // housekeeping every 15 s
const TInt KPingTicks = 4;              // PING after 60 s of silence from us
const TInt KDeadTicks = 12;             // nothing heard for 3 min: drop and reconnect
const TInt KMaxRetryTicks = 8;          // retry at most every 2 min
const TInt KMaxFrame = 16000 + 16;      // payload + tag
const TInt KInBufSize = 2 + KMaxFrame + 1024;

_LIT8(KMagic, "SIG1");

static void MakeNonce(TUint8 aNonce[12], TUint32 aDirection, TUint32 aCounter)
    {
    // 4-byte direction, then the counter as 8 bytes big-endian
    Mem::FillZ(aNonce, 12);
    aNonce[3] = (TUint8)aDirection;
    aNonce[8] = (TUint8)(aCounter >> 24);
    aNonce[9] = (TUint8)(aCounter >> 16);
    aNonce[10] = (TUint8)(aCounter >> 8);
    aNonce[11] = (TUint8)aCounter;
    }

// ===========================================================================
// CSignalWriter
// ===========================================================================

CSignalWriter::CSignalWriter(RSocket& aSocket, CSignalConn& aOwner)
    : CActive(EPriorityStandard), iSocket(aSocket), iOwner(aOwner)
    {
    CActiveScheduler::Add(this);
    }

CSignalWriter::~CSignalWriter()
    {
    Reset();
    iQueue.Close();
    }

void CSignalWriter::QueueL(HBufC8* aData)
    {
    TInt err = iQueue.Append(aData);
    if (err != KErrNone)
        {
        delete aData;
        User::Leave(err);
        }
    if (!IsActive())
        Next();
    }

void CSignalWriter::Reset()
    {
    Cancel();
    iQueue.ResetAndDestroy();
    iError = KErrNone;
    }

void CSignalWriter::Next()
    {
    if (iQueue.Count() == 0)
        return;
    iSocket.Write(*iQueue[0], iStatus);
    SetActive();
    }

void CSignalWriter::RunL()
    {
    if (iStatus.Int() != KErrNone)
        {
        // The socket is gone; the pending read fails too and CSignalConn reconnects.
        iError = iStatus.Int();
        iQueue.ResetAndDestroy();
        return;
        }
    delete iQueue[0];
    iQueue.Remove(0);
    Next();
    }

void CSignalWriter::DoCancel()
    {
    iSocket.CancelWrite();
    }

// ===========================================================================
// CSignalConn
// ===========================================================================

CSignalConn* CSignalConn::NewL(MConnObserver& aObserver)
    {
    CSignalConn* self = new(ELeave) CSignalConn(aObserver);
    CleanupStack::PushL(self);
    self->ConstructL();
    CleanupStack::Pop(self);
    return self;
    }

CSignalConn::CSignalConn(MConnObserver& aObserver)
    : CActive(EPriorityStandard), iObserver(aObserver), iRetryDelay(1)
    {
    CActiveScheduler::Add(this);
    }

void CSignalConn::ConstructL()
    {
    User::LeaveIfError(iSs.Connect());
    iWriter = new(ELeave) CSignalWriter(iSocket, *this);
    iIn = HBufC8::NewL(KInBufSize);
    iTimer = CPeriodic::NewL(CActive::EPriorityStandard);
    iTimer->Start(KTickUs, KTickUs, TCallBack(Tick, this));
    }

CSignalConn::~CSignalConn()
    {
    Cancel();
    if (iTimer)
        iTimer->Cancel();
    delete iTimer;
    delete iWriter;
    CloseSocket();
    if (iConnOpen)
        iConn.Close();
    iSs.Close();
    delete iIn;
    delete iHost;
    }

void CSignalConn::SetServerL(const TDesC& aHost, TInt aPort, const TDesC8& aKey)
    {
    HBufC* host = aHost.AllocL();
    delete iHost;
    iHost = host;
    iPort = aPort;
    iPsk = aKey;
    }

void CSignalConn::SetState(TConnState aState, TInt aError)
    {
    iState = aState;
    TRAPD(ignore, iObserver.ConnStateL(aState, aError));   // no TRAP_IGNORE in 7.0s
    (void)ignore;
    }

// Starts from scratch. Also used by the "Reconnect" button, which brings the
// access point up again too.
void CSignalConn::StartL()
    {
    if (!iHost)
        return;
    iWriter->Reset();
    Cancel();
    CloseSocket();
    if (iState != EConnWaiting && iConnOpen)
        {
        iConn.Close();      // manual reconnect: ask for the access point again
        iConnOpen = EFalse;
        }
    iState = EConnStarting;
    if (!iConnOpen)
        {
        // New connection: always show the access point list (WLAN / GPRS) instead of
        // relying on a default access point, which gave KErrNotReady (-18)
        User::LeaveIfError(iConn.Open(iSs));
        iConnOpen = ETrue;
        iPref.SetDialogPreference(ECommDbDialogPrefPrompt);
        iPref.SetDirection(ECommDbConnectionDirectionOutgoing);
        iConn.Start(iPref, iStatus);
        }
    else
        iConn.Start(iStatus);   // retry on the access point that's already up
    SetActive();
    SetState(EConnStarting);
    }

void CSignalConn::CloseSocket()
    {
    if (iResolverOpen)
        {
        iResolver.Close();
        iResolverOpen = EFalse;
        }
    if (iSocketOpen)
        {
        iSocket.CancelAll();
        iSocket.Close();
        iSocketOpen = EFalse;
        }
    }

void CSignalConn::Drop(TInt aError)
    {
    iWriter->Reset();
    Cancel();
    CloseSocket();
    iIn->Des().Zero();
    if (iState == EConnStarting)
        {
        // The access point didn't come up (or the user cancelled the dialog):
        // don't keep asking; the Reconnect button tries again.
        if (iConnOpen)
            {
            iConn.Close();
            iConnOpen = EFalse;
            }
        SetState(EConnIdle, aError);
        return;
        }
    iTicksToRetry = iRetryDelay;
    if (iRetryDelay < KMaxRetryTicks)
        iRetryDelay *= 2;
    SetState(EConnWaiting, aError);
    }

void CSignalConn::ConnectSocketL()
    {
    iAddr.SetPort(iPort);
    User::LeaveIfError(iSocket.Open(iSs, KAfInet, KSockStream, KProtocolInetTcp, iConn));
    iSocketOpen = ETrue;
    iState = EConnConnecting;
    iSocket.Connect(iAddr, iStatus);
    SetActive();
    SetState(EConnConnecting);
    }

void CSignalConn::Receive()
    {
    iChunk.Zero();
    iSocket.RecvOneOrMore(iChunk, 0, iStatus, iChunkLen);
    SetActive();
    }

void CSignalConn::RunL()
    {
    TInt err = iStatus.Int();
    switch (iState)
        {
    case EConnStarting:
        if (err != KErrNone && err != KErrAlreadyExists)
            {
            Drop(err);
            return;
            }
        if (iAddr.Input(*iHost) == KErrNone)
            {
            ConnectSocketL();
            return;
            }
        User::LeaveIfError(iResolver.Open(iSs, KAfInet, KProtocolInetUdp, iConn));
        iResolverOpen = ETrue;
        iState = EConnResolving;
        iResolver.GetByName(*iHost, iNameEntry, iStatus);
        SetActive();
        SetState(EConnResolving);
        break;

    case EConnResolving:
        if (err != KErrNone)
            {
            Drop(err);
            return;
            }
        iAddr = TInetAddr::Cast(iNameEntry().iAddr);
        iResolver.Close();
        iResolverOpen = EFalse;
        ConnectSocketL();
        break;

    case EConnConnecting:
        {
        if (err != KErrNone)
            {
            Drop(err);
            return;
            }
        // Np only has to be unique per connection: time + tick count + random
        TTime now;
        now.UniversalTime();
        TInt64 t = now.Int64();
        TUint32 w[3];
        w[0] = t.Low();
        w[1] = t.High();
        w[2] = User::TickCount() ^ Math::Random();
        iNp.Copy((const TUint8*)w, 12);
        HBufC8* hello = HBufC8::NewL(16);
        hello->Des().Copy(KMagic);
        hello->Des().Append(iNp);
        iWriter->QueueL(hello);
        iIn->Des().Zero();
        iState = EConnHandshake;
        SetState(EConnHandshake);
        Receive();
        break;
        }

    case EConnHandshake:
    case EConnOnline:
        if (err != KErrNone)
            {
            Drop(err);      // KErrEof when the bridge closes the connection
            return;
            }
        iIn->Des().Append(iChunk);
        HandleInputL();
        if ((iState == EConnHandshake || iState == EConnOnline) && !IsActive())
            Receive();
        break;

    default:
        break;
        }
    }

void CSignalConn::HandleInputL()
    {
    TPtr8 in = iIn->Des();
    if (iState == EConnHandshake)
        {
        if (in.Length() < 16)
            return;
        if (in.Left(4) != KMagic)
            {
            Drop(KErrNotSupported);
            return;
            }
        TUint8 block[64];
        TUint8 k1[32];
        sc_chacha20_block(iPsk.Ptr(), 0, iNp.Ptr(), block);
        Mem::Copy(k1, block, 32);
        sc_chacha20_block(k1, 0, in.Ptr() + 4, block);
        iKey.Copy(block, 32);
        in.Delete(0, 16);
        iTxCount = iRxCount = 0;
        iTicksSinceRx = iTicksSincePing = 0;
        iRetryDelay = 1;
        SetState(EConnOnline);
        }
    while (iState == EConnOnline && in.Length() >= 2)
        {
        TInt n = (in[0] << 8) | in[1];
        if (n < 16 || n > KMaxFrame)
            {
            Drop(KErrCorrupt);
            return;
            }
        if (in.Length() < 2 + n)
            return;
        HBufC8* body = in.Mid(2, n).AllocLC();
        in.Delete(0, 2 + n);
        FrameL(*body);
        CleanupStack::PopAndDestroy(body);
        }
    }

void CSignalConn::FrameL(const TDesC8& aBody)
    {
    TInt len = aBody.Length() - 16;
    HBufC8* plain = HBufC8::NewLC(len > 0 ? len : 1);
    TUint8 nonce[12];
    MakeNonce(nonce, 1, iRxCount);
    if (sc_aead_open(iKey.Ptr(), nonce, 0, 0, aBody.Ptr(), len, aBody.Ptr() + len,
                     (TUint8*)plain->Ptr()) != 0)
        {
        CleanupStack::PopAndDestroy(plain);
        Drop(KErrCorrupt);      // wrong key, or something mangled the data
        return;
        }
    plain->Des().SetLength(len);
    iRxCount++;
    iTicksSinceRx = 0;

    HBufC* text = CnvUtfConverter::ConvertToUnicodeFromUtf8L(*plain);
    CleanupStack::PopAndDestroy(plain);
    CleanupStack::PushL(text);

    // Split at TABs and undo the \\ \t \n escapes
    CDesCArrayFlat* fields = new(ELeave) CDesCArrayFlat(8);
    CleanupStack::PushL(fields);
    HBufC* field = HBufC::NewLC(text->Length());
    TPtr f = field->Des();
    const TDesC& t = *text;
    for (TInt i = 0; i <= t.Length(); i++)
        {
        if (i == t.Length() || t[i] == '\t')
            {
            fields->AppendL(f);
            f.Zero();
            }
        else if (t[i] == '\\' && i + 1 < t.Length())
            {
            i++;
            f.Append(t[i] == 't' ? '\t' : t[i] == 'n' ? '\n' : t[i]);
            }
        else
            f.Append(t[i]);
        }
    CleanupStack::PopAndDestroy(field);
    TRAPD(ignore, iObserver.ConnLineL(*fields));    // a view problem mustn't drop the link
    (void)ignore;
    CleanupStack::PopAndDestroy(2, text);    // fields, text
    }

void CSignalConn::SealL(const TDesC8& aPlain)
    {
    TInt len = aPlain.Length();
    HBufC8* frame = HBufC8::NewL(2 + len + 16);
    TPtr8 p = frame->Des();
    p.SetLength(2 + len + 16);
    p[0] = (TUint8)((len + 16) >> 8);
    p[1] = (TUint8)(len + 16);
    TUint8 nonce[12];
    MakeNonce(nonce, 0, iTxCount++);
    TUint8* out = (TUint8*)p.Ptr() + 2;
    sc_aead_seal(iKey.Ptr(), nonce, 0, 0, aPlain.Ptr(), len, out, out + len);
    iWriter->QueueL(frame);
    }

void CSignalConn::SendL(const TDesC& aLine)
    {
    if (iState != EConnOnline)
        return;
    HBufC8* utf8 = CnvUtfConverter::ConvertFromUnicodeToUtf8L(aLine);
    CleanupStack::PushL(utf8);
    if (utf8->Length() <= KMaxFrame - 16)
        SealL(*utf8);
    CleanupStack::PopAndDestroy(utf8);
    iTicksSincePing = 0;
    }

void CSignalConn::AppendField(TDes& aLine, const TDesC& aField)
    {
    aLine.Append('\t');
    for (TInt i = 0; i < aField.Length(); i++)
        {
        TText c = aField[i];
        if (c == '\\')
            aLine.Append(_L("\\\\"));
        else if (c == '\t')
            aLine.Append(_L("\\t"));
        else if (c == '\n' || c == 0x2029 || c == 0x2028)   // edwin paragraph / line breaks
            aLine.Append(_L("\\n"));
        else if (c >= 0x20 && c != 0xFFFC)                   // no control chars, no pictures
            aLine.Append(c);
        }
    }

void CSignalConn::DoCancel()
    {
    switch (iState)
        {
    case EConnStarting:
        iConn.Close();          // RConnection has no CancelStart; closing completes it
        iConnOpen = EFalse;
        break;
    case EConnResolving:
        iResolver.Cancel();
        break;
    case EConnConnecting:
        iSocket.CancelConnect();
        break;
    case EConnHandshake:
    case EConnOnline:
        iSocket.CancelRecv();
        break;
    default:
        break;
        }
    }

TInt CSignalConn::RunError(TInt aError)
    {
    Drop(aError);
    return KErrNone;
    }

TInt CSignalConn::Tick(TAny* aSelf)
    {
    ((CSignalConn*)aSelf)->DoTick();
    return 0;
    }

void CSignalConn::DoTick()
    {
    if (iState == EConnOnline)
        {
        if (++iTicksSinceRx >= KDeadTicks)
            Drop(KErrTimedOut);
        else if (++iTicksSincePing >= KPingTicks)
            {
            TRAPD(err, SendL(_L("PING")));
            if (err != KErrNone)
                Drop(err);
            }
        }
    else if (iState == EConnWaiting)
        {
        if (--iTicksToRetry <= 0)
            {
            TRAPD(err, StartL());
            if (err != KErrNone)
                Drop(err);
            }
        }
    }
