@echo off
rem build.bat - builds the Signal app on the Win2000 VM in one go:
rem   copies phone\ to C:\Signal\phone (the SDK is on C:), builds for the
rem   phone (armi urel), makes Signal.sis and copies it back next to this file.
rem Run it from the shared folder, e.g. Z:\Signal\build.bat
setlocal
set SRC=%~dp0
set DST=C:\Signal\phone
set REL=C:\Symbian\7.0s\S80_DP2_0_SDK\epoc32\release\armi\urel
set DAT=C:\Symbian\7.0s\S80_DP2_0_SDK\epoc32\data\z\system\apps\Signal

if not exist %DST% mkdir %DST%
xcopy /e /y /q "%SRC%phone\*" %DST%\
C:
cd \Signal\phone

rem No stale binaries: a failed build must not package an old one
if exist %REL%\Signal.app del %REL%\Signal.app
if exist %DAT%\Signal.rsc del %DAT%\Signal.rsc
if exist Signal.sis del Signal.sis

call bldmake bldfiles
call abld build armi urel
if not exist %REL%\Signal.app goto fail
if not exist %DAT%\Signal.rsc goto fail
makesis Signal.pkg
if not exist Signal.sis goto fail
copy /y Signal.sis "%SRC%Signal.sis"
echo.
echo OK: Signal.sis is in %SRC%
goto end

:fail
echo.
echo BUILD FAILED - see the messages above
:end
endlocal
