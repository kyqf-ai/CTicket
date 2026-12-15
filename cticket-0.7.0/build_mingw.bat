@echo off
rem MinGW-w64 (gcc) build. Output goes to build\.
setlocal
if not exist dist\cticket.c ( python tools\amalgamate.py || exit /b 1 )
if not exist build mkdir build
gcc -std=c99 -O2 -Wall -Wextra -pedantic -Idist -c dist\cticket.c -o build\cticket.o || exit /b 1
ar rcs build\libcticket.a build\cticket.o || exit /b 1
set LIBS=-Lbuild -lcticket -lgdi32 -luser32 -lcomdlg32 -lwinspool
set CFL=-std=c99 -O2 -Wall -Wextra -Idist -Iexamples
gcc %CFL% examples\sample_invoice.c %LIBS% -o build\sample_invoice.exe   || exit /b 1
gcc %CFL% examples\render_pbm.c     %LIBS% -o build\render_pbm.exe       || exit /b 1
gcc %CFL% examples\print_invoice.c  %LIBS% -o build\cticket_print.exe    || exit /b 1
gcc %CFL% examples\preview_demo.c   %LIBS% -o build\cticket_preview.exe  || exit /b 1
gcc %CFL% -Itools examples\live_preview.c %LIBS% -o build\cticket_live.exe || exit /b 1
gcc %CFL% -Iexamples examples\editor_win.c %LIBS% -o build\cticket_editor.exe || exit /b 1
gcc %CFL% -Itools tools\ctkt_tool.c %LIBS% -o build\ctkt_tool.exe || exit /b 1
echo Build OK.
