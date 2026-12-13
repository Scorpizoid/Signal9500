// Signal.h
// Signal - Signal messenger app for the Nokia 9500 (Series 80 v2.0), via the bridge.
// See ..\PROTOCOL.txt for what goes over the wire.

#ifndef SIGNAL_H
#define SIGNAL_H

#include <eikapp.h>
#include <eikdoc.h>
#include <eikappui.h>
#include <coecntrl.h>
#include <es_sock.h>
#include <in_sock.h>
#include <badesca.h>
#include <commdbconnpref.h>

class CEikEdwin;
class CFbsBitmap;
class CImageDecoder;

const TUid KUidSignalApp = { 0x01000A1F };     // must match UID3 in Signal.mmp

// ===========================================================================
// Connection to the bridge: RConnection + TCP socket, handshake, encrypted frames
// ===========================================================================

enum TConnState
    {
    EConnIdle,          // nothing going on (no signal.ini, or stopped)
    EConnStarting,      // bringing up the access point
    EConnResolving,
    EConnConnecting,
    EConnHandshake,
    EConnOnline,
    EConnWaiting        // lost; retrying after a pause
    };

class MConnObserver
    {
public:
    virtual void ConnStateL(TConnState aState, TInt aError) = 0;
    virtual void ConnLineL(const CDesCArray& aFields) = 0;
    };

class CSignalWriter;

class CSignalConn : public CActive
    {
public:
    static CSignalConn* NewL(MConnObserver& aObserver);
    ~CSignalConn();
    void SetServerL(const TDesC& aHost, TInt aPort, const TDesC8& aKey);
    void StartL();          // (re)connect now
    void SendL(const TDesC& aLine);     // one TAB-separated command, fields already escaped
    TConnState State() const { return iState; }
    static void AppendField(TDes& aLine, const TDesC& aField);  // TAB + escaped field
    static TInt FieldLength(const TDesC& aField) { return aField.Length() * 2 + 1; }

private:
    CSignalConn(MConnObserver& aObserver);
    void ConstructL();
    void RunL();
    void DoCancel();
    TInt RunError(TInt aError);
    void SetState(TConnState aState, TInt aError = KErrNone);
    void Drop(TInt aError);
    void CloseSocket();
    void ConnectSocketL();
    void Receive();
    void HandleInputL();
    void FrameL(const TDesC8& aBody);
    void SealL(const TDesC8& aPlain);
    static TInt Tick(TAny* aSelf);
    void DoTick();

private:
    MConnObserver& iObserver;
    TConnState iState;
    RSocketServ iSs;
    RConnection iConn;
    TBool iConnOpen;
    TCommDbConnPref iPref;  // must live while Start() runs
    RSocket iSocket;
    TBool iSocketOpen;
    RHostResolver iResolver;
    TBool iResolverOpen;
    TNameEntry iNameEntry;
    TInetAddr iAddr;
    CSignalWriter* iWriter;
    CPeriodic* iTimer;

    HBufC* iHost;
    TInt iPort;
    TBuf8<32> iPsk;
    TBuf8<32> iKey;         // session key
    TBuf8<12> iNp;
    TUint32 iTxCount;
    TUint32 iRxCount;

    TBuf8<1024> iChunk;
    TSockXfrLength iChunkLen;
    HBufC8* iIn;            // received bytes not yet handled

    TInt iTicksSinceRx;
    TInt iTicksSincePing;
    TInt iTicksToRetry;
    TInt iRetryDelay;       // in ticks, doubles on each failure
    };

// Writes queued byte strings to the socket one after another.
class CSignalWriter : public CActive
    {
public:
    CSignalWriter(RSocket& aSocket, CSignalConn& aOwner);
    ~CSignalWriter();
    void QueueL(HBufC8* aData);     // takes ownership
    void Reset();
    TInt iError;                    // last write error, read by the owner
private:
    void Next();
    void RunL();
    void DoCancel();
private:
    RSocket& iSocket;
    CSignalConn& iOwner;
    RPointerArray<HBufC8> iQueue;
    };

// Decodes one JPEG (a photo from the bridge) into a bitmap, in the background.
class MImageObserver
    {
public:
    virtual void ImageDecodedL(TInt aError) = 0;
    };

class CSignalImage : public CActive
    {
public:
    CSignalImage(MImageObserver& aObserver);
    ~CSignalImage();
    void DecodeL(HBufC8* aJpeg);    // takes ownership; ImageDecodedL when done
    CFbsBitmap* Bitmap() const { return iReady ? iBitmap : NULL; }
    void Reset();
private:
    void RunL();
    void DoCancel();
    TInt RunError(TInt aError);
private:
    MImageObserver& iObserver;
    HBufC8* iJpeg;          // the decoder reads it while it works
    CImageDecoder* iDecoder;
    CFbsBitmap* iBitmap;
    TBool iReady;
    };

// ===========================================================================
// Data shown by the view
// ===========================================================================

const TInt KMaxMsgImages = 8;

struct TChatItem
    {
    TInt iId;
    TInt iUnread;
    TUint iSecs;
    TBuf<20> iWhen;
    TBuf<48> iName;
    TBuf<64> iPreview;
    };

class CMsg : public CBase
    {
public:
    ~CMsg() { delete iText; }
    TInt iId;           // bridge's message id; 0 while sending
    TInt iRef;          // our SEND reference while sending
    TBool iOut;
    TBool iFailed;
    TBuf<20> iWhen;
    TBuf<48> iSender;
    HBufC* iText;
    TInt iImages[KMaxMsgImages];    // the bridge's photo ids (MSG field 8)
    TInt iImageCount;
    };

struct TLayoutLine     // one wrapped line of the conversation
    {
    TInt iMsg;
    TInt iStart;
    TInt iLen;
    TBool iFirst;       // first line: starts with time + sender
    };

// ===========================================================================
// The view: chat list on the left, conversation + edit line on the right
// ===========================================================================

class CSignalView : public CCoeControl, public MConnObserver, public MImageObserver
    {
public:
    static CSignalView* NewL(const TRect& aRect);
    ~CSignalView();
    TKeyResponse OfferKeyEventL(const TKeyEvent& aKeyEvent, TEventCode aType);
    TCoeInputCapabilities InputCapabilities() const;
    void SendCurrentL();
    void ShowChatsL();
    void ReconnectL();
    void SetForegroundL(TBool aForeground);

    // MConnObserver
    void ConnStateL(TConnState aState, TInt aError);
    void ConnLineL(const CDesCArray& aFields);

    // MImageObserver
    void ImageDecodedL(TInt aError);

private:
    void ConstructL(const TRect& aRect);
    void LoadConfigL();
    TInt CountComponentControls() const;
    CCoeControl* ComponentControl(TInt aIndex) const;
    void SizeChanged();
    void Draw(const TRect& aRect) const;
    void DrawList(CWindowGc& aGc) const;
    void DrawConversation(CWindowGc& aGc) const;

    void OpenChatL(TInt aIndex);
    void SetChatFocus(TBool aChat);
    void SendCmdL(const TDesC& aCmd, TInt aNum1 = -1, TInt aNum2 = -1);
    void OnChatL(const CDesCArray& aF);
    void OnMsgL(const CDesCArray& aF);
    void OnSentL(const CDesCArray& aF, TBool aFailed);
    void Notify(TInt aChat, const TDesC& aText);
    TInt FindChat(TInt aId) const;
    void SortChats();
    void Relayout();
    void WrapL(TInt aMsg, const TDesC& aText, TInt aFirstWidth, TInt aWidth);
    TInt PrefixWidth(const CMsg& aMsg) const;
    TInt CurrentChatIndex() const;

    // Photo viewer (Enter on an empty edit line)
    TInt ImageToOpen() const;
    TInt NextImage(TInt aId, TInt aStep) const;
    void OpenImageL(TInt aId);
    void RequestImageL();
    void CloseImage();
    void OnImageLineL(const CDesCArray& aF);
    void ImageFailed(const TDesC& aWhy);
    TKeyResponse ImageKeyL(TUint aCode);
    void DrawImage(CWindowGc& aGc) const;
    TInt ImageScrollMax() const;

private:
    CEikEdwin* iEditor;
    CSignalConn* iConn;
    RArray<TChatItem> iChats;
    RPointerArray<CMsg> iMsgs;
    RArray<TLayoutLine> iLines;
    TInt iSelected;         // highlighted row in the chat list
    TInt iCurrent;          // id of the open chat, 0 = none
    TBool iChatFocus;       // keys go to the conversation
    TBool iLoadingChats;
    TBool iForeground;
    TInt iScroll;           // lines scrolled up from the newest
    TInt iNextRef;
    TBuf<80> iStatus;
    TBool iConfigOk;
    TRect iListRect, iTitleRect, iMsgRect, iEditRect;

    TBool iViewing;         // the photo viewer is up
    TInt iImageId;          // photo being shown or loaded
    TInt iImageLen;         // JPEG size from IMGINFO
    HBufC8* iImageData;     // JPEG arriving in IMGDATA frames
    CSignalImage* iImage;
    TBool iImageFit;        // whole photo on screen / fill the width and scroll
    TInt iImageScroll;      // pixels scrolled down
    TBuf<80> iImageNote;    // progress or error
    };

// ===========================================================================
// App UI, document, application
// ===========================================================================

class CSignalAppUi : public CEikAppUi
    {
public:
    void ConstructL();
    ~CSignalAppUi();
private:
    void HandleCommandL(TInt aCommand);
    void HandleForegroundEventL(TBool aForeground);
private:
    CSignalView* iView;
    };

class CSignalDocument : public CEikDocument
    {
public:
    CSignalDocument(CEikApplication& aApp) : CEikDocument(aApp) {}
private:
    CEikAppUi* CreateAppUiL() { return new(ELeave) CSignalAppUi; }
    };

class CSignalApplication : public CEikApplication
    {
private:
    TUid AppDllUid() const { return KUidSignalApp; }
    CApaDocument* CreateDocumentL() { return new(ELeave) CSignalDocument(*this); }
    };

#endif
