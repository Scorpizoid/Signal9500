// SignalApp.cpp
// App UI and the DLL entry points.

#include <eikenv.h>
#include <eikbtgpc.h>
#include <eikon.hrh>

#include "Signal.h"
#include "Signal.hrh"
#include <Signal.rsg>

void CSignalAppUi::ConstructL()
    {
    BaseConstructL();
    iView = CSignalView::NewL(ClientRect());
    AddToStackL(iView);

    // The .rss labels are ASCII only; put the real Finnish ones in here
    CEikButtonGroupContainer* cba = CEikButtonGroupContainer::Current();
    if (cba)
        {
        cba->SetCommandL(0, ESignalCmdSend, _L("L\xE4het\xE4"));
        cba->SetCommandL(2, ESignalCmdReconnect, _L("Yhdist\xE4"));
        cba->DrawNow();
        }
    }

CSignalAppUi::~CSignalAppUi()
    {
    if (iView)
        {
        RemoveFromStack(iView);
        delete iView;
        }
    }

void CSignalAppUi::HandleCommandL(TInt aCommand)
    {
    switch (aCommand)
        {
    case ESignalCmdSend:
        iView->SendCurrentL();
        break;
    case ESignalCmdChats:
        iView->ShowChatsL();
        break;
    case ESignalCmdReconnect:
        iView->ReconnectL();
        break;
    case EEikCmdExit:
        Exit();
        break;
    default:
        break;
        }
    }

void CSignalAppUi::HandleForegroundEventL(TBool aForeground)
    {
    CEikAppUi::HandleForegroundEventL(aForeground);
    if (iView)
        iView->SetForegroundL(aForeground);
    }

// Polymorphic DLL entry points

EXPORT_C CApaApplication* NewApplication()
    {
    return new CSignalApplication;
    }

GLDEF_C TInt E32Dll(TDllReason /*aReason*/)
    {
    return KErrNone;
    }
