@echo off
setlocal
set "ROOT=%~dp0"
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 (
  echo [ERROR] vcvars64.bat failed
  exit /b 1
)
pushd "%ROOT%"
if not exist obj mkdir obj

set "INCS=/Isrc /IE:\Programs\vcpkg\installed\x64-windows-static\include"
set "DEFS=/DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS"
set "FLAGS=/nologo /std:c++20 /utf-8 /O2 /MT /EHsc /W3 /GS- /GR-"

cl %FLAGS% %DEFS% %INCS% /Fo:obj\ /c src\p1_platform.cpp src\p2_image.cpp src\p3_compose.cpp src\p4_ani.cpp src\p5_drop.cpp src\ui_layout.cpp src\ui_commands.cpp src\ui_paint.cpp src\ui_input.cpp src\p7_app.cpp src\ClassRonin_QRData.cpp
if errorlevel 1 goto fail

rc /nologo /I src /fo obj\app.res src\app.rc
if errorlevel 1 goto fail

link /nologo /SUBSYSTEM:WINDOWS /OUT:CustomCursor.exe /LIBPATH:E:\Programs\vcpkg\installed\x64-windows-static\lib ^
  obj\p1_platform.obj obj\p2_image.obj obj\p3_compose.obj obj\p4_ani.obj obj\p5_drop.obj obj\ui_layout.obj obj\ui_commands.obj obj\ui_paint.obj obj\ui_input.obj obj\p7_app.obj obj\ClassRonin_QRData.obj obj\app.res ^
  user32.lib gdi32.lib ole32.lib oleaut32.lib shlwapi.lib shell32.lib comdlg32.lib comctl32.lib msimg32.lib uuid.lib advapi32.lib ^
  gif.lib libwebp.lib libwebpdemux.lib windowscodecs.lib
if errorlevel 1 goto fail

echo [OK] CustomCursor.exe
popd
endlocal
exit /b 0

:fail
echo [FAILED]
popd
endlocal
exit /b 1
