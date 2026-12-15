@echo off
rem Run from "x64 Native Tools Command Prompt for VS". Output goes to build\.
rem Uses the single-file distribution dist\cticket.c (run "python tools\amalgamate.py" to regenerate it).
setlocal
if not exist dist\cticket.c ( python tools\amalgamate.py || exit /b 1 )
if not exist build mkdir build
set CFL=/nologo /W4 /utf-8 /D_CRT_SECURE_NO_WARNINGS /Idist /Iexamples
cl %CFL% /O2 /c dist\cticket.c /Fobuild\cticket.obj || exit /b 1
lib /nologo build\cticket.obj /OUT:build\cticket.lib || exit /b 1
set LIBS=build\cticket.lib gdi32.lib user32.lib comdlg32.lib winspool.lib
cl %CFL% examples\sample_invoice.c %LIBS% /Fe:build\sample_invoice.exe   /Fobuild\ || exit /b 1
cl %CFL% examples\render_pbm.c     %LIBS% /Fe:build\render_pbm.exe       /Fobuild\ || exit /b 1
cl %CFL% examples\print_invoice.c  %LIBS% /Fe:build\cticket_print.exe    /Fobuild\ || exit /b 1
cl %CFL% examples\preview_demo.c   %LIBS% /Fe:build\cticket_preview.exe  /Fobuild\ || exit /b 1
cl %CFL% /Itools examples\live_preview.c %LIBS% /Fe:build\cticket_live.exe       /Fobuild\ || exit /b 1
cl %CFL% /Iexamples examples\editor_win.c %LIBS% /Fe:build\cticket_editor.exe   /Fobuild\ || exit /b 1
cl %CFL% /Itools tools\ctkt_tool.c %LIBS% /Fe:build\ctkt_tool.exe         /Fobuild\ || exit /b 1
echo.
echo Build OK. Try: build\sample_invoice.exe  then  build\cticket_preview.exe invoice.ctkt invoice_data.txt
