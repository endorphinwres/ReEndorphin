@echo off
setlocal enabledelayedexpansion

set "ROOT=%~dp0"
set "BUILD=%ROOT%build"
set "VK_INC=%ROOT%third_party\vulkan\include"
if defined VULKAN_SDK (
    if exist "%VULKAN_SDK%\Include\vulkan\vulkan.h" set "VK_INC=%VULKAN_SDK%\Include"
)

:: Locate Visual Studio 32-bit (x86) developer environment via vswhere
set "VCVARS="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
    for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
        if exist "%%i\VC\Auxiliary\Build\vcvars32.bat" set "VCVARS=%%i\VC\Auxiliary\Build\vcvars32.bat"
    )
)
if not defined VCVARS (
    echo [ERROR] Could not find Visual Studio with x86 C++ build tools.
    echo Run this script from an x86 Native Tools Command Prompt or install MSVC x86 tools.
    exit /b 1
)

call "%VCVARS%" >nul
if errorlevel 1 exit /b 1

if not exist "%BUILD%" mkdir "%BUILD%"

echo [ReEndo] Building 32-bit opengl32.dll...
set "VER_DEF="
if defined REENDO_VERSION set "VER_DEF=/DREENDO_VERSION=\"%REENDO_VERSION%\""
cl /nologo /O2 /MT /W0 /TC /c ^
    /Fo"%BUILD%\ufbx.obj" "%ROOT%third_party\ufbx\ufbx.c"
if errorlevel 1 exit /b 1
cl /nologo /O2 /MT /EHsc /W3 /std:c++17 /arch:AVX2 /c ^
    /Fo"%BUILD%\karma_solver_avx2.obj" "%ROOT%src\karma_solver_avx2.cpp"
if errorlevel 1 exit /b 1
cl /nologo /O2 /MT /EHsc /W3 /std:c++17 %VER_DEF% ^
    /I"%VK_INC%" /I"%ROOT%src" ^
    /Fo"%BUILD%\\" /Fe"%BUILD%\opengl32.dll" ^
    "%ROOT%src\vk_backend.cpp" "%ROOT%src\gl_frontend.cpp" "%BUILD%\karma_solver_avx2.obj" "%BUILD%\ufbx.obj" ^
    /LD /link /DEF:"%ROOT%src\opengl32.def" user32.lib gdi32.lib shell32.lib oleaut32.lib advapi32.lib
if errorlevel 1 exit /b 1

if exist "%ROOT%assets\ReEndo_GettingStarted.html" copy /y "%ROOT%assets\ReEndo_GettingStarted.html" "%BUILD%\" >nul
if exist "%ROOT%assets\ReEndo_Logo.png" copy /y "%ROOT%assets\ReEndo_Logo.png" "%BUILD%\" >nul
if exist "%ROOT%assets\ReEndo.ico" copy /y "%ROOT%assets\ReEndo.ico" "%BUILD%\" >nul

echo [ReEndo] Built: %BUILD%\opengl32.dll

if /i "%~1"=="test" (
    echo [ReEndo] Building and running verification tests...
    cl /nologo /O2 /MT /EHsc /std:c++17 "%ROOT%tests\test_tree_opts.cpp" /Fo"%BUILD%\\" /Fe"%BUILD%\test_tree_opts.exe"
    if errorlevel 1 exit /b 1
    cl /nologo /O2 /MT /EHsc /W3 /std:c++17 "%ROOT%tests\test_qol.cpp" /Fo"%BUILD%\\" /Fe"%BUILD%\test_qol.exe"
    if errorlevel 1 exit /b 1
    cl /nologo /O2 /MT /EHsc /W3 /std:c++17 "%ROOT%tests\test_mesh_collision.cpp" /Fo"%BUILD%\\" /Fe"%BUILD%\test_mesh_collision.exe"
    if errorlevel 1 exit /b 1
    cl /nologo /O2 /MT /EHsc /W3 /std:c++17 "%ROOT%tests\test_fast_obj.cpp" /Fo"%BUILD%\\" /Fe"%BUILD%\test_fast_obj.exe"
    if errorlevel 1 exit /b 1
    cl /nologo /O2 /MT /EHsc /W3 /std:c++17 /I"%ROOT%src" "%ROOT%tests\test_mp4_export.cpp" /Fo"%BUILD%\\" /Fe"%BUILD%\test_mp4_export.exe"
    if errorlevel 1 exit /b 1
    cl /nologo /O2 /MT /EHsc /W3 /std:c++17 /I"%ROOT%src" "%ROOT%tests\test_karma_solver.cpp" "%BUILD%\karma_solver_avx2.obj" /Fo"%BUILD%\\" /Fe"%BUILD%\test_karma_solver.exe"
    if errorlevel 1 exit /b 1
    cl /nologo /O2 /MT /EHsc /W3 /std:c++17 /I"%ROOT%src" "%ROOT%tests\test_version_check.cpp" /Fo"%BUILD%\\" /Fe"%BUILD%\test_version_check.exe"
    if errorlevel 1 exit /b 1
    cl /nologo /O2 /MT /EHsc /W3 /std:c++17 /I"%ROOT%src" "%ROOT%tests\test_anim_retarget.cpp" "%BUILD%\ufbx.obj" /Fo"%BUILD%\\" /Fe"%BUILD%\test_anim_retarget.exe"
    if errorlevel 1 exit /b 1
    cl /nologo /O2 /MT /EHsc /W3 /std:c++17 /I"%ROOT%src" "%ROOT%tests\test_camera_keyframes.cpp" /Fo"%BUILD%\\" /Fe"%BUILD%\test_camera_keyframes.exe"
    if errorlevel 1 exit /b 1
    cl /nologo /O2 /MT "%ROOT%tests\test_large_scene.c" /Fo"%BUILD%\\" /Fe"%BUILD%\test_large_scene.exe" user32.lib gdi32.lib opengl32.lib
    if errorlevel 1 exit /b 1
    cl /nologo /O2 /MT "%ROOT%tests\test_fixes.c" /Fo"%BUILD%\\" /Fe"%BUILD%\test_fixes.exe" user32.lib gdi32.lib opengl32.lib
    if errorlevel 1 exit /b 1
    cl /nologo /O2 /MT "%ROOT%tests\test_endorphin_vk.c" /Fo"%BUILD%\\" /Fe"%BUILD%\test_endorphin_vk.exe" user32.lib gdi32.lib opengl32.lib glu32.lib
    if errorlevel 1 exit /b 1
    cl /nologo /O2 /MT "%ROOT%tests\bench_vram_dl.c" /Fo"%BUILD%\\" /Fe"%BUILD%\bench_vram_dl.exe" user32.lib gdi32.lib opengl32.lib
    if errorlevel 1 exit /b 1
    pushd "%BUILD%"
    .\test_tree_opts.exe
    if errorlevel 1 (popd & exit /b 1)
    .\test_qol.exe
    if errorlevel 1 (popd & exit /b 1)
    .\test_mesh_collision.exe
    if errorlevel 1 (popd & exit /b 1)
    .\test_fast_obj.exe
    if errorlevel 1 (popd & exit /b 1)
    .\test_mp4_export.exe
    if errorlevel 1 (popd & exit /b 1)
    .\test_karma_solver.exe
    if errorlevel 1 (popd & exit /b 1)
    .\test_version_check.exe
    if errorlevel 1 (popd & exit /b 1)
    .\test_anim_retarget.exe
    if errorlevel 1 (popd & exit /b 1)
    .\test_camera_keyframes.exe
    if errorlevel 1 (popd & exit /b 1)
    .\test_large_scene.exe
    if errorlevel 1 (popd & exit /b 1)
    .\test_fixes.exe
    if errorlevel 1 (popd & exit /b 1)
    .\test_endorphin_vk.exe
    if errorlevel 1 (popd & exit /b 1)
    .\bench_vram_dl.exe
    if errorlevel 1 (popd & exit /b 1)
    popd
    echo [ReEndo] All tests passed!
)
endlocal
