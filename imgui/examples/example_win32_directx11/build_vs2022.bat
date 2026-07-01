@REM Build for VS 2022 (no legacy DXSDK needed — uses Windows SDK)
@set OUT_DIR=Debug
@set OUT_EXE=example_win32_directx11
@set SDK_INC=C:\Program Files (x86)\Windows Kits\10\Include\10.0.22621.0
@set SDK_LIB=C:\Program Files (x86)\Windows Kits\10\Lib\10.0.22621.0\um\x64
@set INCLUDES=/I..\.. /I..\..\backends /I "%SDK_INC%\um" /I "%SDK_INC%\shared"
@set SOURCES=main.cpp ..\..\backends\imgui_impl_dx11.cpp ..\..\backends\imgui_impl_win32.cpp ..\..\imgui*.cpp
@set LIBS=/LIBPATH:"%SDK_LIB%" d3d11.lib d3dcompiler.lib dxgi.lib
@if not exist %OUT_DIR% mkdir %OUT_DIR%
cl /nologo /Zi /MD /utf-8 %INCLUDES% /D UNICODE /D _UNICODE %SOURCES% /Fe%OUT_DIR%/%OUT_EXE%.exe /Fo%OUT_DIR%/ /link %LIBS%
