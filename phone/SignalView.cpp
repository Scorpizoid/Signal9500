// SignalView.cpp
// The whole UI in one control: chat list on the left, the open conversation on the
// right (IRC style, to fit the 9500's 200-pixel-high screen) and an edit line under it.

#include <eikenv.h>
#include <eikedwin.h>
#include <f32file.h>

#include "Signal.h"

const TInt KListWidth = 180;
const TInt KIndent = 14;           // continuation lines of a message
const TInt KHistory = 40;          // messages fetched when a chat opens

#define KTitleBg TRgb(220, 226, 236)
#define KSelBg TRgb(40, 70, 140)
#define KOpenBg TRgb(205, 215, 235)
#define KGrey TRgb(120, 120, 120)
#define KOwnName TRgb(30, 70, 170)
#define KOtherName TRgb(150, 30, 30)
#define KUnread TRgb(200, 40, 40)

_LIT(KMe, "Sin\xE4");

static TInt ToInt(const TDesC& aDes)
    {
    TLex lex(aDes);
    TInt v = 0;
    lex.Val(v);
    return v;
    }

// ===========================================================================
// Construction and configuration
// ===========================================================================

CSignalView* CSignalView::NewL(const TRect& aRect)
    {
    CSignalView* self = new(ELeave) CSignalView;
    CleanupStack::PushL(self);
    self->ConstructL(aRect);
    CleanupStack::Pop(self);
    return self;
    }

void CSignalView::ConstructL(const TRect& aRect)
    {
    CreateWindowL();
    iConn = CSignalConn::NewL(*this);
    iEditor = new(ELeave) CEikEdwin;
    iEditor->SetContainerWindowL(*this);
    iEditor->ConstructL(CEikEdwin::ENoAutoSelection | CEikEdwin::EJustAutoCurEnd, 0, 1000, 1);
    iEditor->SetFocus(EFalse);
    iForeground = ETrue;
    SetRect(aRect);
    ActivateL();
    LoadConfigL();
    if (iConfigOk)
        iConn->StartL();
    }

CSignalView::~CSignalView()
    {
    delete iConn;
    delete iEditor;
    iChats.Close();
    iMsgs.ResetAndDestroy();
    iLines.Close();
    }

// signal.ini (made by "signal_bridge.py newkey"): host=, port=, key= (64 hex digits).
// Looked for on the memory card (D:) first, then the phone memory (C:).
void CSignalView::LoadConfigL()
    {
    iConfigOk = EFalse;
    RFs& fs = CEikonEnv::Static()->FsSession();
    TBuf8<512> data;
    RFile file;
    if (file.Open(fs, _L("D:\\Signal\\signal.ini"), EFileRead) != KErrNone &&
        file.Open(fs, _L("C:\\Signal\\signal.ini"), EFileRead) != KErrNone)
        {
        iStatus = _L("signal.ini puuttuu (D:\\Signal tai C:\\Signal)");
        return;
        }
    file.Read(data);
    file.Close();

    TBuf<100> host;
    TInt port = 7700;
    TBuf8<32> key;
    TPtrC8 rest(data);
    while (rest.Length() > 0)
        {
        TInt nl = rest.Locate('\n');
        TPtrC8 line = nl >= 0 ? rest.Left(nl) : rest;
        rest.Set(nl >= 0 ? rest.Mid(nl + 1) : TPtrC8());
        TInt eq = line.Locate('=');
        if (eq <= 0)
            continue;
        TPtrC8 name = line.Left(eq);
        TBuf8<100> value;
        value.Copy(line.Mid(eq + 1).Left(100));
        value.Trim();
        if (name == _L8("host"))
            host.Copy(value);
        else if (name == _L8("port"))
            {
            TLex8 lex(value);
            lex.Val(port);
            }
        else if (name == _L8("key") && value.Length() == 64)
            {
            for (TInt i = 0; i < 64; i += 2)
                {
                TLex8 lex(value.Mid(i, 2));
                TUint b = 0;
                if (lex.Val(b, EHex) != KErrNone)
                    break;
                key.Append((TUint8)b);
                }
            }
        }
    if (host.Length() == 0 || key.Length() != 32)
        {
        iStatus = _L("signal.ini: host tai key puuttuu");
        return;
        }
    iConn->SetServerL(host, port, key);
    iConfigOk = ETrue;
    }

// ===========================================================================
// Layout and drawing
// ===========================================================================

TInt CSignalView::CountComponentControls() const
    {
    return 1;
    }

CCoeControl* CSignalView::ComponentControl(TInt /*aIndex*/) const
    {
    return iEditor;
    }

void CSignalView::SizeChanged()
    {
    const CFont* font = CEikonEnv::Static()->NormalFont();
    const TInt lineH = font->HeightInPixels() + 2;
    TRect r = Rect();
    TInt listW = Min(KListWidth, r.Width() / 3);
    TInt titleH = lineH + 4;
    TInt editH = lineH + 8;
    iListRect = TRect(r.iTl, TSize(listW, r.Height()));
    TRect right(r.iTl.iX + listW + 1, r.iTl.iY, r.iBr.iX, r.iBr.iY);
    iTitleRect = TRect(right.iTl, TSize(right.Width(), titleH));
    iEditRect = TRect(right.iTl.iX + 2, right.iBr.iY - editH, right.iBr.iX - 2, right.iBr.iY - 2);
    iMsgRect = TRect(right.iTl.iX, iTitleRect.iBr.iY, right.iBr.iX, iEditRect.iTl.iY - 2);
    TRect ed = iEditRect;
    ed.Shrink(2, 2);
    iEditor->SetExtent(ed.iTl, ed.Size());
    Relayout();
    }

void CSignalView::Draw(const TRect& /*aRect*/) const
    {
    CWindowGc& gc = SystemGc();
    gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    gc.SetBrushColor(KRgbWhite);
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    gc.DrawRect(Rect());
    gc.UseFont(CEikonEnv::Static()->NormalFont());
    DrawList(gc);
    DrawConversation(gc);

    gc.SetPenStyle(CGraphicsContext::ESolidPen);
    gc.SetPenColor(KGrey);
    gc.DrawLine(TPoint(iListRect.iBr.iX, Rect().iTl.iY), TPoint(iListRect.iBr.iX, Rect().iBr.iY));
    gc.SetBrushStyle(CGraphicsContext::ENullBrush);
    gc.SetPenColor(iChatFocus ? KSelBg : KGrey);
    gc.DrawRect(iEditRect);
    gc.DiscardFont();
    }

void CSignalView::DrawList(CWindowGc& aGc) const
    {
    const CFont* font = CEikonEnv::Static()->NormalFont();
    const TInt lineH = font->HeightInPixels() + 2;
    const TInt ascent = font->AscentInPixels();
    TRect title(iListRect.iTl, TSize(iListRect.Width(), iTitleRect.Height()));

    aGc.SetPenStyle(CGraphicsContext::ENullPen);
    aGc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    aGc.SetBrushColor(KTitleBg);
    aGc.DrawRect(title);
    aGc.SetPenStyle(CGraphicsContext::ESolidPen);
    aGc.SetPenColor(KRgbBlack);
    aGc.SetBrushStyle(CGraphicsContext::ENullBrush);
    aGc.DrawText(_L("Keskustelut"), TPoint(title.iTl.iX + 4, title.iTl.iY + 2 + ascent));

    TInt y = title.iBr.iY + 1;
    const TInt rowH = lineH + 2;
    const TInt visible = (iListRect.iBr.iY - y) / rowH;
    if (iChats.Count() == 0)
        {
        aGc.SetPenColor(KGrey);
        aGc.DrawText(iLoadingChats ? _L("Ladataan...") : _L("Ei keskusteluja"),
            TPoint(iListRect.iTl.iX + 4, y + 2 + ascent));
        return;
        }
    TInt top = (visible > 0 && iSelected >= visible) ? iSelected - visible + 1 : 0;
    for (TInt i = top; i < iChats.Count() && i < top + visible; i++, y += rowH)
        {
        const TChatItem& c = iChats[i];
        TRect row(iListRect.iTl.iX, y, iListRect.iBr.iX, y + rowH);
        TBool sel = i == iSelected && !iChatFocus;
        TBool open = c.iId == iCurrent;
        if (sel || open)
            {
            aGc.SetPenStyle(CGraphicsContext::ENullPen);
            aGc.SetBrushStyle(CGraphicsContext::ESolidBrush);
            aGc.SetBrushColor(sel ? KSelBg : KOpenBg);
            aGc.DrawRect(row);
            aGc.SetBrushStyle(CGraphicsContext::ENullBrush);
            aGc.SetPenStyle(CGraphicsContext::ESolidPen);
            }
        TInt right = row.iBr.iX - 4;
        if (c.iUnread > 0)
            {
            TBuf<8> n;
            n.Format(_L("(%d)"), c.iUnread);
            right -= font->TextWidthInPixels(n);
            aGc.SetPenColor(sel ? KRgbWhite : KUnread);
            aGc.DrawText(n, TPoint(right, y + 1 + ascent));
            right -= 4;
            }
        TInt room = right - (row.iTl.iX + 4);
        TPtrC name(c.iName.Left(font->TextCount(c.iName, room)));
        aGc.SetPenColor(sel ? KRgbWhite : KRgbBlack);
        aGc.DrawText(name, TPoint(row.iTl.iX + 4, y + 1 + ascent));
        }
    }

void CSignalView::DrawConversation(CWindowGc& aGc) const
    {
    const CFont* font = CEikonEnv::Static()->NormalFont();
    const TInt lineH = font->HeightInPixels() + 2;
    const TInt ascent = font->AscentInPixels();

    // Title bar: chat name on the left, connection status on the right
    aGc.SetPenStyle(CGraphicsContext::ENullPen);
    aGc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    aGc.SetBrushColor(KTitleBg);
    aGc.DrawRect(iTitleRect);
    aGc.SetBrushStyle(CGraphicsContext::ENullBrush);
    aGc.SetPenStyle(CGraphicsContext::ESolidPen);
    TInt baseline = iTitleRect.iTl.iY + 2 + ascent;
    TInt statusW = font->TextWidthInPixels(iStatus);
    aGc.SetPenColor(KGrey);
    aGc.DrawText(iStatus, TPoint(iTitleRect.iBr.iX - 4 - statusW, baseline));
    TInt idx = CurrentChatIndex();
    TPtrC name(idx >= 0 ? TPtrC(iChats[idx].iName) : TPtrC(_L("Signal")));
    TInt room = iTitleRect.Width() - statusW - 16;
    aGc.SetPenColor(KRgbBlack);
    aGc.DrawText(name.Left(font->TextCount(name, room)), TPoint(iTitleRect.iTl.iX + 4, baseline));

    if (!iCurrent)
        {
        aGc.SetPenColor(KGrey);
        aGc.DrawText(_L("Valitse keskustelu nuolilla ja Enterill\xE4."),
            TPoint(iMsgRect.iTl.iX + 6, iMsgRect.iTl.iY + 4 + ascent));
        return;
        }

    // Messages, newest line at the bottom
    const TInt visible = iMsgRect.Height() / lineH;
    TInt last = iLines.Count() - 1 - iScroll;
    TInt y = iMsgRect.iBr.iY - lineH + ascent;
    for (TInt i = last; i >= 0 && i > last - visible; i--, y -= lineH)
        {
        const TLayoutLine& l = iLines[i];
        const CMsg& m = *iMsgs[l.iMsg];
        TInt x = iMsgRect.iTl.iX + 4;
        if (l.iFirst)
            {
            aGc.SetPenColor(m.iFailed ? KUnread : KGrey);
            aGc.DrawText(m.iWhen, TPoint(x, y));
            x += font->TextWidthInPixels(m.iWhen) + 4;
            aGc.SetPenColor(m.iOut ? KOwnName : KOtherName);
            aGc.DrawText(m.iSender, TPoint(x, y));
            x += font->TextWidthInPixels(m.iSender);
            aGc.DrawText(_L(": "), TPoint(x, y));
            x += font->TextWidthInPixels(_L(": "));
            }
        else
            x += KIndent;
        aGc.SetPenColor(m.iId == 0 && !m.iFailed ? KGrey : KRgbBlack);
        aGc.DrawText(m.iText->Mid(l.iStart, l.iLen), TPoint(x, y));
        }
    if (iScroll > 0)
        {
        // small down-pointing triangle: there's more below
        aGc.SetPenColor(KGrey);
        TInt ax = iMsgRect.iBr.iX - 12, ay = iMsgRect.iBr.iY - 8;
        for (TInt k = 0; k < 4; k++)
            aGc.DrawLine(TPoint(ax + k, ay + k), TPoint(ax + 8 - k, ay + k));
        }
    }

TInt CSignalView::PrefixWidth(const CMsg& aMsg) const
    {
    const CFont* font = CEikonEnv::Static()->NormalFont();
    return font->TextWidthInPixels(aMsg.iWhen) + 4 + font->TextWidthInPixels(aMsg.iSender)
        + font->TextWidthInPixels(_L(": "));
    }

void CSignalView::Relayout()
    {
    iLines.Reset();
    TInt w = iMsgRect.Width() - 8;
    for (TInt i = 0; i < iMsgs.Count(); i++)
        {
        TRAPD(err, WrapL(i, *iMsgs[i]->iText, w - PrefixWidth(*iMsgs[i]), w - KIndent));
        if (err != KErrNone)
            break;
        }
    TInt visible = iMsgRect.Height() / (CEikonEnv::Static()->NormalFont()->HeightInPixels() + 2);
    TInt maxScroll = Max(0, iLines.Count() - visible);
    if (iScroll > maxScroll)
        iScroll = maxScroll;
    }

void CSignalView::WrapL(TInt aMsg, const TDesC& aText, TInt aFirstWidth, TInt aWidth)
    {
    const CFont* font = CEikonEnv::Static()->NormalFont();
    TLayoutLine line;
    line.iMsg = aMsg;
    line.iFirst = ETrue;
    TInt pos = 0;
    do
        {
        TInt width = Max(line.iFirst ? aFirstWidth : aWidth, 20);
        TPtrC rest = aText.Mid(pos);
        TInt nl = rest.Locate('\n');
        TPtrC para = nl >= 0 ? rest.Left(nl) : rest;
        TInt n = font->TextCount(para, width);
        TInt take, skip = 0;
        if (n >= para.Length())
            {
            take = para.Length();
            skip = nl >= 0 ? 1 : 0;
            }
        else
            {
            TInt space = para.Left(n).LocateReverse(' ');
            if (space > 0)
                {
                take = space;
                skip = 1;
                }
            else
                take = Max(n, 1);
            }
        line.iStart = pos;
        line.iLen = take;
        User::LeaveIfError(iLines.Append(line));
        line.iFirst = EFalse;
        pos += take + skip;
        }
    while (pos < aText.Length());
    }

// ===========================================================================
// Keys and commands
// ===========================================================================

TCoeInputCapabilities CSignalView::InputCapabilities() const
    {
    // Lets the FEP (Chr key character table etc.) talk to the edit line
    if (iChatFocus)
        return iEditor->InputCapabilities();
    return TCoeInputCapabilities(TCoeInputCapabilities::ENone);
    }

TKeyResponse CSignalView::OfferKeyEventL(const TKeyEvent& aKeyEvent, TEventCode aType)
    {
    if (aType != EEventKey)
        return EKeyWasNotConsumed;
    TUint code = aKeyEvent.iCode;

    if (!iChatFocus)
        {
        switch (code)
            {
        case EKeyUpArrow:
            if (iSelected > 0)
                iSelected--;
            DrawNow();
            return EKeyWasConsumed;
        case EKeyDownArrow:
            if (iSelected < iChats.Count() - 1)
                iSelected++;
            DrawNow();
            return EKeyWasConsumed;
        case EKeyEnter:
        case EKeyRightArrow:
            OpenChatL(iSelected);
            return EKeyWasConsumed;
        default:
            break;
            }
        if (code >= 0x20 && code < ENonCharacterKeyBase && iChats.Count() > 0)
            {
            // Typing in the list opens the highlighted chat and starts the message
            OpenChatL(iSelected);
            if (iChatFocus)
                iEditor->OfferKeyEventL(aKeyEvent, aType);
            return EKeyWasConsumed;
            }
        return EKeyWasNotConsumed;
        }

    switch (code)
        {
    case EKeyEscape:
        SetChatFocus(EFalse);
        return EKeyWasConsumed;
    case EKeyEnter:
        SendCurrentL();
        return EKeyWasConsumed;
    case EKeyUpArrow:
        iScroll++;
        Relayout();
        DrawNow();
        return EKeyWasConsumed;
    case EKeyDownArrow:
        if (iScroll > 0)
            iScroll--;
        DrawNow();
        return EKeyWasConsumed;
    case EKeyLeftArrow:
        if (iEditor->TextLength() == 0)
            {
            SetChatFocus(EFalse);
            return EKeyWasConsumed;
            }
        break;
    default:
        break;
        }
    return iEditor->OfferKeyEventL(aKeyEvent, aType);
    }

void CSignalView::SetChatFocus(TBool aChat)
    {
    if (aChat && !iCurrent)
        return;
    iChatFocus = aChat;
    iEditor->SetFocus(aChat);
    if (!aChat)
        {
        TInt idx = CurrentChatIndex();
        if (idx >= 0)
            iSelected = idx;
        }
    DrawNow();
    }

void CSignalView::OpenChatL(TInt aIndex)
    {
    if (aIndex < 0 || aIndex >= iChats.Count())
        return;
    TChatItem& chat = iChats[aIndex];
    if (chat.iId != iCurrent)
        {
        iCurrent = chat.iId;
        iMsgs.ResetAndDestroy();
        iLines.Reset();
        iScroll = 0;
        SendCmdL(_L("HIST"), iCurrent, KHistory);
        }
    if (chat.iUnread > 0)
        {
        chat.iUnread = 0;
        SendCmdL(_L("READ"), iCurrent);
        }
    SetChatFocus(ETrue);
    }

void CSignalView::SendCmdL(const TDesC& aCmd, TInt aNum1, TInt aNum2)
    {
    TBuf<64> line(aCmd);
    TBuf<12> num;
    if (aNum1 >= 0)
        {
        num.Num(aNum1);
        CSignalConn::AppendField(line, num);
        }
    if (aNum2 >= 0)
        {
        num.Num(aNum2);
        CSignalConn::AppendField(line, num);
        }
    iConn->SendL(line);
    }

void CSignalView::SendCurrentL()
    {
    if (!iCurrent)
        {
        CEikonEnv::Static()->InfoMsg(_L("Valitse ensin keskustelu"));
        return;
        }
    TInt len = iEditor->TextLength();
    if (len == 0)
        return;
    if (iConn->State() != EConnOnline)
        {
        CEikonEnv::Static()->InfoMsg(_L("Ei yhteytt\xE4 siltaan"));
        return;
        }
    HBufC* text = HBufC::NewLC(len);
    TPtr t = text->Des();
    iEditor->GetText(t);
    for (TInt i = 0; i < t.Length(); i++)
        if (t[i] == 0x2029 || t[i] == 0x2028)
            t[i] = '\n';

    TBuf<12> num;
    HBufC* line = HBufC::NewLC(40 + CSignalConn::FieldLength(t));
    TPtr l = line->Des();
    l.Copy(_L("SEND"));
    num.Num(iCurrent);
    CSignalConn::AppendField(l, num);
    num.Num(++iNextRef);
    CSignalConn::AppendField(l, num);
    CSignalConn::AppendField(l, t);
    iConn->SendL(l);
    CleanupStack::PopAndDestroy(line);

    // Shown greyed until the bridge confirms it (SENT replaces it with the real one)
    CMsg* msg = new(ELeave) CMsg;
    CleanupStack::PushL(msg);
    msg->iRef = iNextRef;
    msg->iOut = ETrue;
    msg->iWhen = _L("...");
    msg->iSender = KMe;
    User::LeaveIfError(iMsgs.Append(msg));
    CleanupStack::Pop(msg);
    msg->iText = text;
    CleanupStack::Pop(text);

    iEditor->SetTextL(&KNullDesC());
    iScroll = 0;
    Relayout();
    DrawNow();
    }

void CSignalView::ShowChatsL()
    {
    if (iChatFocus)
        SetChatFocus(EFalse);
    else if (iChats.Count() == 0)
        CEikonEnv::Static()->InfoMsg(iConfigOk ? _L("Ei viel\xE4 keskusteluja") : TPtrC(iStatus));
    else
        OpenChatL(iSelected);
    }

void CSignalView::ReconnectL()
    {
    if (!iConfigOk)
        LoadConfigL();      // maybe signal.ini has been copied over since
    if (iConfigOk)
        iConn->StartL();
    else
        CEikonEnv::Static()->InfoMsg(iStatus);      // still no usable signal.ini
    DrawNow();
    }

void CSignalView::SetForegroundL(TBool aForeground)
    {
    iForeground = aForeground;
    TInt idx = CurrentChatIndex();
    if (aForeground && idx >= 0 && iChats[idx].iUnread > 0)
        {
        iChats[idx].iUnread = 0;
        SendCmdL(_L("READ"), iCurrent);
        DrawDeferred();
        }
    }

// ===========================================================================
// From the bridge
// ===========================================================================

void CSignalView::ConnStateL(TConnState aState, TInt aError)
    {
    switch (aState)
        {
    case EConnIdle:
        if (aError != KErrNone)
            iStatus.Format(_L("Ei yhteytt\xE4 (%d)"), aError);
        else
            iStatus = _L("Ei yhteytt\xE4");
        break;
    case EConnStarting:
        iStatus = _L("Avataan yhteytt\xE4...");
        break;
    case EConnResolving:
    case EConnConnecting:
    case EConnHandshake:
        iStatus = _L("Yhdistet\xE4\xE4n...");
        break;
    case EConnOnline:
        {
        iStatus = _L("Yhdistetty");
        TBuf<40> hello(_L("HELLO"));
        CSignalConn::AppendField(hello, _L("1"));
        CSignalConn::AppendField(hello, _L("Nokia 9500"));
        iConn->SendL(hello);
        iLoadingChats = ETrue;
        iConn->SendL(_L("CHATS"));
        if (iCurrent)
            {
            // Catch up on whatever came while we were away
            iMsgs.ResetAndDestroy();
            iLines.Reset();
            SendCmdL(_L("HIST"), iCurrent, KHistory);
            }
        break;
        }
    case EConnWaiting:
        iStatus.Format(_L("Katkesi (%d), yritet\xE4\xE4n pian"), aError);
        break;
        }
    DrawDeferred();
    }

void CSignalView::ConnLineL(const CDesCArray& aF)
    {
    if (aF.Count() == 0)
        return;
    TPtrC cmd = aF[0];
    if (cmd == _L("CHAT"))
        OnChatL(aF);
    else if (cmd == _L("MSG"))
        OnMsgL(aF);
    else if (cmd == _L("SENT"))
        OnSentL(aF, EFalse);
    else if (cmd == _L("FAIL"))
        OnSentL(aF, ETrue);
    else if (cmd == _L("END") && aF.Count() > 1)
        {
        if (aF[1] == _L("CHATS"))
            iLoadingChats = EFalse;
        DrawDeferred();
        }
    else if (cmd == _L("ERR") && aF.Count() > 1)
        CEikonEnv::Static()->InfoMsg(aF[1]);
    }

TInt CSignalView::FindChat(TInt aId) const
    {
    for (TInt i = 0; i < iChats.Count(); i++)
        if (iChats[i].iId == aId)
            return i;
    return KErrNotFound;
    }

TInt CSignalView::CurrentChatIndex() const
    {
    return iCurrent ? FindChat(iCurrent) : KErrNotFound;
    }

// Newest first; keeps the highlight on the same chat
void CSignalView::SortChats()
    {
    TInt selId = iSelected < iChats.Count() ? iChats[iSelected].iId : 0;
    for (TInt i = 1; i < iChats.Count(); i++)
        {
        TChatItem item = iChats[i];
        TInt j = i;
        while (j > 0 && iChats[j - 1].iSecs < item.iSecs)
            {
            iChats[j] = iChats[j - 1];
            j--;
            }
        iChats[j] = item;
        }
    TInt idx = FindChat(selId);
    iSelected = idx >= 0 ? idx : 0;
    }

// CHAT <chat> <unread> <when> <name> <preview> <secs>
void CSignalView::OnChatL(const CDesCArray& aF)
    {
    if (aF.Count() < 7)
        return;
    TChatItem item;
    item.iId = ToInt(aF[1]);
    item.iUnread = ToInt(aF[2]);
    item.iWhen = aF[3].Left(item.iWhen.MaxLength());
    item.iName = aF[4].Left(item.iName.MaxLength());
    item.iPreview = aF[5].Left(item.iPreview.MaxLength());
    TLex lex(aF[6]);
    item.iSecs = 0;
    lex.Val(item.iSecs);

    if (item.iId == iCurrent && iForeground && item.iUnread > 0)
        {
        // Already on screen: tell the bridge (and the sender) it's been read
        item.iUnread = 0;
        SendCmdL(_L("READ"), iCurrent);
        }
    TInt idx = FindChat(item.iId);
    if (idx >= 0)
        iChats[idx] = item;
    else
        User::LeaveIfError(iChats.Append(item));
    SortChats();
    DrawDeferred();
    }

// MSG <chat> <id> <when> <dir> <sender> <text>
void CSignalView::OnMsgL(const CDesCArray& aF)
    {
    if (aF.Count() < 7)
        return;
    TInt chat = ToInt(aF[1]);
    TInt id = ToInt(aF[2]);
    TBool out = aF[4] == _L("o");
    if (chat != iCurrent)
        {
        if (!out && !iLoadingChats)
            Notify(chat, aF[6]);
        return;
        }

    CMsg* msg = NULL;
    for (TInt i = 0; i < iMsgs.Count(); i++)
        if (iMsgs[i]->iId == id)
            msg = iMsgs[i];     // edited or deleted: replace the text
    HBufC* text = aF[6].AllocL();
    if (msg)
        {
        delete msg->iText;
        msg->iText = text;
        }
    else
        {
        CleanupStack::PushL(text);
        msg = new(ELeave) CMsg;
        CleanupStack::PushL(msg);
        // Keep our own unconfirmed messages last
        TInt pos = iMsgs.Count();
        while (pos > 0 && iMsgs[pos - 1]->iId == 0)
            pos--;
        User::LeaveIfError(iMsgs.Insert(msg, pos));
        CleanupStack::Pop(2, text);
        msg->iText = text;
        msg->iId = id;
        msg->iOut = out;
        }
    msg->iWhen = aF[3].Left(msg->iWhen.MaxLength());
    msg->iSender = aF[5].Left(msg->iSender.MaxLength());
    if (!out && !iForeground)
        Notify(chat, *text);
    Relayout();
    DrawDeferred();
    }

// SENT <ref> <id> <when>  /  FAIL <ref> <reason>
void CSignalView::OnSentL(const CDesCArray& aF, TBool aFailed)
    {
    if (aF.Count() < 3)
        return;
    TInt ref = ToInt(aF[1]);
    for (TInt i = 0; i < iMsgs.Count(); i++)
        {
        CMsg* m = iMsgs[i];
        if (m->iId != 0 || m->iRef != ref)
            continue;
        if (aFailed)
            {
            m->iFailed = ETrue;
            m->iWhen = _L("EI L\xC4HTENYT");
            TBuf<80> info(_L("Ei l\xE4htenyt: "));
            info.Append(aF[2].Left(info.MaxLength() - info.Length()));
            CEikonEnv::Static()->InfoMsg(info);
            }
        else
            {
            // The bridge already sent the real message as MSG
            iMsgs.Remove(i);
            delete m;
            }
        break;
        }
    Relayout();
    DrawDeferred();
    }

void CSignalView::Notify(TInt aChat, const TDesC& aText)
    {
    TBuf<100> info;
    TInt idx = FindChat(aChat);
    if (idx >= 0)
        {
        info = iChats[idx].iName;
        info.Append(_L(": "));
        }
    info.Append(aText.Left(info.MaxLength() - info.Length()));
    for (TInt i = 0; i < info.Length(); i++)
        if (info[i] == '\n')
            info[i] = ' ';
    CEikonEnv::Static()->InfoMsg(info);
    CEikonEnv::Beep();
    }
