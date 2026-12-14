@echo off
rem Builds the launcher, loader and mods into bin\ (32-bit, matching the game), and the editor
rem into bin\editor\.
rem   build.cmd             into bin\, the copy you play
rem   build.cmd <folder>    into another folder instead, such as a staging copy of bin\ that
rem                         tools\stage.ps1 makes (stage\<name>\): its build leftovers go to
rem                         build\stage-<name>\, so several builds can run at once.
rem   build.cmd -native     only the launcher, loader and mods (C++)    (before a folder, if any)
rem   build.cmd -editor     only the editor (C#)
rem   build.cmd -all        everything again, changed or not (else only what changed is built)
rem What the compilers say goes to build\build.log (shown if the build fails); a build into another
rem folder keeps its own, build\stage-<name>\build.log, so two builds at once don't share one.
rem
rem The project folder is reached through a drive letter of its own (subst) while it builds: MSBuild
rem can't copy into a folder whose path has an apostrophe (C:\Users\Jo's PC\...), and Visual Studio's
rem vcvarsall.bat can stop there too. vcvarsall runs in a cmd of its own, from that drive, and the
rem settings it makes are taken from there.
setlocal
set "HERE=%~dp0"
rem What to build: -native, -editor (else both); -all builds again what hasn't changed too.
set "DO_NATIVE=1"
set "DO_EDITOR=1"
set "ALL="
if /i "%~1"=="-native" (set "DO_EDITOR=" & shift)
if /i "%~1"=="-editor" (set "DO_NATIVE=" & shift)
if /i "%~1"=="-all" (set "ALL=-All" & shift)
if /i "%~1"=="-native" (set "DO_EDITOR=" & shift)
if /i "%~1"=="-editor" (set "DO_NATIVE=" & shift)
if /i "%~1"=="-all" (set "ALL=-All" & shift)
set "STAGE=%~1"
set "SHOWN=%~dp0bin"
if not "%~1"=="" set "SHOWN=%~f1"
set "STAGENAME=%~nx1"
if not "%STAGE%"=="" set "STAGE=%~f1"
set "LOGDIR=%HERE%build"
if not "%STAGE%"=="" set "LOGDIR=%HERE%build\stage-%STAGENAME%"
if not exist "%LOGDIR%" mkdir "%LOGDIR%"
set "LOG=%LOGDIR%\build.log"
echo Build %DATE% %TIME% > "%LOG%"

rem The MCP servers Claude runs from bin\ (bin\live_analysis_mcp.exe, bin\editor\RfaEditorMcp.exe) keep their
rem files locked, so a build into bin\ closes them first; Claude starts them again when it next uses them.
if "%STAGE%"=="" (
    taskkill /f /im RfaEditorMcp.exe >> "%LOG%" 2>&1
    taskkill /f /im live_analysis_mcp.exe >> "%LOG%" 2>&1
)

rem Visual Studio's C++ tools: vswhere (any edition, Build Tools too, previews too), else the usual folders.
set "VCVARS="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do if exist "%%i\VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=%%i\VC\Auxiliary\Build\vcvarsall.bat"
if not defined VCVARS if exist "%VSWHERE%" for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -prerelease -products * -property installationPath`) do if exist "%%i\VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=%%i\VC\Auxiliary\Build\vcvarsall.bat"
if not defined VCVARS for /d %%v in ("%ProgramFiles%\Microsoft Visual Studio\*" "%ProgramFiles(x86)%\Microsoft Visual Studio\*") do for /d %%e in ("%%~v\*") do if exist "%%~e\VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=%%~e\VC\Auxiliary\Build\vcvarsall.bat"
if not defined VCVARS (echo Visual Studio C++ tools not found: no vcvarsall.bat under Program Files\Microsoft Visual Studio & exit /b 1)
echo vcvarsall: %VCVARS% >> "%LOG%"

set "DRIVE="
rem The letter the last build used is tried first: the editor's build leftovers keep the path they were made
rem through, and with the same letter they are used again (an incremental build) instead of made afresh.
set "LASTDRIVE="
if exist "%LOGDIR%\drive.txt" set /p LASTDRIVE=<"%LOGDIR%\drive.txt"
if defined LASTDRIVE if not exist %LASTDRIVE%\ (subst %LASTDRIVE% "%HERE:~0,-1%" >> "%LOG%" 2>&1 & if exist %LASTDRIVE%\build.cmd set "DRIVE=%LASTDRIVE%")
rem Each free-looking letter is tried in turn, and the first one that really maps to this folder is kept.
rem A letter can look free and still be refused ("Drive already SUBSTed": a build stopped before it let
rem go, its folder has moved since, or another window made it), so a refusal just moves on to the next.
for %%d in (R S T U V W X Y Z Q P O N M L K J I H G) do if not defined DRIVE if not exist %%d:\ (subst %%d: "%HERE:~0,-1%" >> "%LOG%" 2>&1 & if exist %%d:\build.cmd set "DRIVE=%%d:")
if not defined DRIVE (echo No free drive letter to build through, see %LOG% & exit /b 1)
if not exist %DRIVE%\build.cmd (echo Couldn't map %DRIVE% to the project folder & exit /b 1)
> "%LOGDIR%\drive.txt" echo %DRIVE%
set "ROOT=%DRIVE%\"
set "OUT=%ROOT%bin"
set "OBJ=%ROOT%build"
if not "%STAGE%"=="" set "OUT=%STAGE%"
if not "%STAGE%"=="" set "OBJ=%ROOT%build\stage-%STAGENAME%"
cd /d %ROOT%

rem vcvarsall x86 in a cmd of its own; its settings (set) into a file, then into this one.
rem What vcvarsall says goes to a file of its own first, and it is told not to start its usage
rem report: that helper keeps running with the file it was writing to still open, and the log must
rem stay free for the compilers below.
set "VSCMD_SKIP_SENDTELEMETRY=1"
set "ENVFILE=%LOGDIR%\vcvars-env.txt"
cmd /d /c ""%VCVARS%" x86 > "%LOGDIR%\vcvars.log" 2>&1 && set > "%ENVFILE%""
type "%LOGDIR%\vcvars.log" >> "%LOG%" 2>nul
if not exist "%ENVFILE%" (echo vcvarsall failed >> "%LOG%" & goto :fail_unmapped)
for /f "usebackq tokens=1* delims==" %%a in ("%ENVFILE%") do set "%%a=%%b"
del "%ENVFILE%" >nul 2>&1
where cl >> "%LOG%" 2>&1 || (echo vcvarsall didn't give the C++ compiler cl.exe >> "%LOG%" & goto :fail_unmapped)

if not exist "%OUT%\mods" mkdir "%OUT%\mods"
if not exist "%OBJ%" mkdir "%OBJ%"
if not exist "%OUT%\rfa_mods.ini" copy /y "%ROOT%config\rfa_mods.ini" "%OUT%\rfa_mods.ini" >nul

rem /MP: a target's source files compile at once, one per processor.
set CFLAGS=/nologo /std:c++17 /permissive- /O2 /MT /W3 /EHsc /MP /DUNICODE /D_UNICODE /I"%ROOT%src\common"
if not defined DO_NATIVE goto :native_done
pushd "%OBJ%"

rem Only what changed is built: a target is built again when its output is missing or older than any file
rem of its sources' folder, src\common, ImGui's library (for those with menus), build.cmd or tools\stale.ps1
rem (one PowerShell run asks for all of them; -all builds everything).
rem Dear ImGui (src\third_party\imgui), for the in-game menus, is compiled once into imgui.lib (its core
rem files; NDEBUG leaves out its debug checks, which would stop the game with a dialog), which each DLL with
rem menus links: every DLL still has its own copy. The loader hosts it, with its Direct3D 11 and Win32 backends.
set "IMGUI=%ROOT%src\third_party\imgui"
set "IMGUILIB=%OBJ%\imgui\imgui.lib"
set "M=%ROOT%src\mods"
set "C=%ROOT%src\common|%ROOT%build.cmd|%ROOT%tools\stale.ps1"
set "STALE=%OBJ%\stale.txt"
if exist "%STALE%" del "%STALE%"
powershell -NoProfile -ExecutionPolicy Bypass -File "%ROOT%tools\stale.ps1" -List "%STALE%" %ALL% ^
    "imgui|%IMGUILIB%|%IMGUI%|%ROOT%build.cmd" ^
    "launcher|%OUT%\RFAModLauncher.exe|%ROOT%src\launcher|%C%" ^
    "rf4hook|%OUT%\msimg32.dll|%ROOT%src\rf4hook|%C%" ^
    "loader|%OUT%\rfa_loader.dll|%ROOT%src\loader|%IMGUI%\backends|%IMGUILIB%|%C%" ^
    "rfa_qol|%OUT%\mods\rfa_qol.dll|%M%\rfa_qol|%IMGUILIB%|%C%" ^
    "live_analysis_mcp|%OUT%\live_analysis_mcp.exe|%M%\rfa_qol\live_analysis_mcp.cpp|%C%" ^
    "guerrilla_world|%OUT%\mods\guerrilla_world.dll|%M%\guerrilla_world|%C%" ^
    "guerrilla_hud|%OUT%\mods\guerrilla_hud.dll|%M%\guerrilla_hud|%IMGUILIB%|%C%" ^
    "guerrilla_vehicles|%OUT%\mods\guerrilla_vehicles.dll|%M%\guerrilla_vehicles|%IMGUILIB%|%C%" ^
    "guerrilla_people|%OUT%\mods\guerrilla_people.dll|%M%\guerrilla_people|%C%" ^
    "guerrilla_save|%OUT%\mods\guerrilla_save.dll|%M%\guerrilla_save|%C%" ^
    "guerrilla_campaign|%OUT%\mods\guerrilla_campaign.dll|%M%\guerrilla_campaign|%C%" ^
    "guerrilla_kiosks|%OUT%\mods\guerrilla_kiosks.dll|%M%\guerrilla_kiosks|%C%" ^
    "guerrilla_voices|%OUT%\mods\guerrilla_voices.dll|%M%\guerrilla_voices|%C%" ^
    "guerrilla_gear|%OUT%\mods\guerrilla_gear.dll|%M%\guerrilla_gear|%IMGUILIB%|%C%" >> "%LOG%" 2>&1
rem If PowerShell couldn't tell, everything is built.
if not exist "%STALE%" (echo imgui& echo launcher& echo rf4hook& echo loader& echo rfa_qol& echo live_analysis_mcp& echo guerrilla_world& echo guerrilla_hud& echo guerrilla_vehicles& echo guerrilla_people& echo guerrilla_save& echo guerrilla_campaign& echo guerrilla_kiosks& echo guerrilla_voices& echo guerrilla_gear) > "%STALE%"
set "BUILT=0"
for /f "usebackq delims=" %%t in ("%STALE%") do if not "%%t"=="" set /a BUILT+=1
if "%BUILT%"=="0" (echo The launcher, loader and mods are up to date.) else (echo Building the launcher, loader and mods: %BUILT% to build ...)

findstr /x /i /c:"imgui" "%STALE%" >nul 2>&1 && (
    if not exist "%OBJ%\imgui" mkdir "%OBJ%\imgui"
    cl %CFLAGS% /DNDEBUG /c "%IMGUI%\imgui.cpp" "%IMGUI%\imgui_draw.cpp" "%IMGUI%\imgui_tables.cpp" "%IMGUI%\imgui_widgets.cpp" /Fo"%OBJ%\imgui\\" >> "%LOG%" 2>&1 || goto :fail
    lib /nologo /out:"%IMGUILIB%" "%OBJ%\imgui\imgui.obj" "%OBJ%\imgui\imgui_draw.obj" "%OBJ%\imgui\imgui_tables.obj" "%OBJ%\imgui\imgui_widgets.obj" >> "%LOG%" 2>&1 || goto :fail
)
findstr /x /i /c:"launcher" "%STALE%" >nul 2>&1 && (cl %CFLAGS% "%ROOT%src\launcher\launcher.cpp" /Fe"%OUT%\RFAModLauncher.exe" /link /SUBSYSTEM:WINDOWS user32.lib shell32.lib advapi32.lib >> "%LOG%" 2>&1 || goto :fail)
rem msimg32.dll: RFA-Mod in the game's own launcher (rf4_launcher.exe, beside which it must be: copy it to the game's folder if bin\ isn't it)
findstr /x /i /c:"rf4hook" "%STALE%" >nul 2>&1 && (cl %CFLAGS% /DNDEBUG /LD "%ROOT%src\rf4hook\rf4hook.cpp" /Fe"%OUT%\msimg32.dll" /link /DEF:"%ROOT%src\rf4hook\rf4hook.def" /IMPLIB:rf4hook.lib user32.lib gdi32.lib advapi32.lib comdlg32.lib shell32.lib >> "%LOG%" 2>&1 || goto :fail)
findstr /x /i /c:"loader" "%STALE%" >nul 2>&1 && (cl %CFLAGS% /DNDEBUG /I"%IMGUI%" /LD "%ROOT%src\loader\loader.cpp" "%ROOT%src\loader\menus.cpp" "%IMGUI%\backends\imgui_impl_dx11.cpp" "%IMGUI%\backends\imgui_impl_win32.cpp" "%IMGUILIB%" /Fe"%OUT%\rfa_loader.dll" /link /IMPLIB:rfa_loader.lib user32.lib >> "%LOG%" 2>&1 || goto :fail)
rem rfa_qol.dll: the quality-of-life mods (borderless, console, fov, video_settings, spawner), one
rem source file each, in one DLL. The loader skips their old DLLs if an older build left them in bin\mods.
findstr /x /i /c:"rfa_qol" "%STALE%" >nul 2>&1 && (cl %CFLAGS% /DNDEBUG /I"%IMGUI%" /LD "%M%\rfa_qol\*.cpp" "%IMGUILIB%" /Fe"%OUT%\mods\rfa_qol.dll" /link /IMPLIB:rfa_qol.lib user32.lib psapi.lib dbghelp.lib >> "%LOG%" 2>&1 || goto :fail)
rem live_analysis_mcp.exe: standalone MCP server for live analysis
findstr /x /i /c:"live_analysis_mcp" "%STALE%" >nul 2>&1 && (cl %CFLAGS% "%M%\rfa_qol\live_analysis_mcp.cpp" /Fe"%OUT%\live_analysis_mcp.exe" >> "%LOG%" 2>&1 || goto :fail)
findstr /x /i /c:"guerrilla_world" "%STALE%" >nul 2>&1 && (cl %CFLAGS% /LD "%M%\guerrilla_world\guerrilla_world.cpp" /Fe"%OUT%\mods\guerrilla_world.dll" /link /IMPLIB:guerrilla_world.lib >> "%LOG%" 2>&1 || goto :fail)
rem guerrilla_hud.dll: Guerrilla's HUD, and its keys' F7 window (ImGui).
findstr /x /i /c:"guerrilla_hud" "%STALE%" >nul 2>&1 && (cl %CFLAGS% /DNDEBUG /I"%IMGUI%" /LD "%M%\guerrilla_hud\*.cpp" "%IMGUILIB%" /Fe"%OUT%\mods\guerrilla_hud.dll" /link /IMPLIB:guerrilla_hud.lib user32.lib >> "%LOG%" 2>&1 || goto :fail)
rem guerrilla_vehicles.dll: Guerrilla's vehicles, and the flyer controls' F7 menu item (ImGui).
findstr /x /i /c:"guerrilla_vehicles" "%STALE%" >nul 2>&1 && (cl %CFLAGS% /DNDEBUG /I"%IMGUI%" /LD "%M%\guerrilla_vehicles\*.cpp" "%IMGUILIB%" /Fe"%OUT%\mods\guerrilla_vehicles.dll" /link /IMPLIB:guerrilla_vehicles.lib user32.lib >> "%LOG%" 2>&1 || goto :fail)
findstr /x /i /c:"guerrilla_people" "%STALE%" >nul 2>&1 && (cl %CFLAGS% /LD "%M%\guerrilla_people\*.cpp" /Fe"%OUT%\mods\guerrilla_people.dll" /link /IMPLIB:guerrilla_people.lib >> "%LOG%" 2>&1 || goto :fail)
findstr /x /i /c:"guerrilla_save" "%STALE%" >nul 2>&1 && (cl %CFLAGS% /LD "%M%\guerrilla_save\guerrilla_save.cpp" /Fe"%OUT%\mods\guerrilla_save.dll" /link /IMPLIB:guerrilla_save.lib >> "%LOG%" 2>&1 || goto :fail)
rem guerrilla_campaign.dll: Guerrilla's alert level (and, being made, the rest of its campaign's systems).
findstr /x /i /c:"guerrilla_campaign" "%STALE%" >nul 2>&1 && (cl %CFLAGS% /LD "%M%\guerrilla_campaign\*.cpp" /Fe"%OUT%\mods\guerrilla_campaign.dll" /link /IMPLIB:guerrilla_campaign.lib >> "%LOG%" 2>&1 || goto :fail)
rem guerrilla_kiosks.dll: Guerrilla's EDF news kiosks (their screens; the broadcast's voice and music next).
findstr /x /i /c:"guerrilla_kiosks" "%STALE%" >nul 2>&1 && (cl %CFLAGS% /LD "%M%\guerrilla_kiosks\*.cpp" /Fe"%OUT%\mods\guerrilla_kiosks.dll" /link /IMPLIB:guerrilla_kiosks.lib >> "%LOG%" 2>&1 || goto :fail)
rem guerrilla_voices.dll: Guerrilla's NPC voices (personas, lines and their rules; an export to play a line on a person).
findstr /x /i /c:"guerrilla_voices" "%STALE%" >nul 2>&1 && (cl %CFLAGS% /LD "%M%\guerrilla_voices\*.cpp" /Fe"%OUT%\mods\guerrilla_voices.dll" /link /IMPLIB:guerrilla_voices.lib >> "%LOG%" 2>&1 || goto :fail)
rem guerrilla_gear.dll: Guerrilla's weapons' room, hammer and movement, and its upgrades' F7 window (ImGui).
findstr /x /i /c:"guerrilla_gear" "%STALE%" >nul 2>&1 && (cl %CFLAGS% /DNDEBUG /I"%IMGUI%" /LD "%M%\guerrilla_gear\*.cpp" "%IMGUILIB%" /Fe"%OUT%\mods\guerrilla_gear.dll" /link /IMPLIB:guerrilla_gear.lib user32.lib >> "%LOG%" 2>&1 || goto :fail)
rem guerrilla_hud's scripts, which editor\GuerrillaBuilder.exe packs with Guerrilla's HUD documents.
xcopy /i /y /q "%ROOT%src\mods\guerrilla_hud\*.lua" "%OUT%\mods\guerrilla_hud" >nul || goto :fail

popd
:native_done
rem overrides\ mirrors the game folder (one folder per archive), so copy the whole tree.
xcopy /e /i /y /q "%ROOT%src\overrides" "%OUT%\overrides" >nul || goto :fail_unpopped
rem console.ini is yours to edit: only copy the template if there is none yet.
if not exist "%OUT%\console.ini" copy /y "%ROOT%config\console.ini" "%OUT%\console.ini" >nul
rem The templates again, in bin\defaults\: each time it starts, the launcher adds the settings they
rem have and your bin\rfa_mods.ini and bin\console.ini lack, keeping your values.
if not exist "%OUT%\defaults" mkdir "%OUT%\defaults"
copy /y "%ROOT%config\rfa_mods.ini" "%OUT%\defaults\rfa_mods.ini" >nul || goto :fail_unpopped
copy /y "%ROOT%config\console.ini" "%OUT%\defaults\console.ini" >nul || goto :fail_unpopped

if not defined DO_EDITOR goto :done
rem The editor is C# and needs the .NET 10 SDK. Its build leftovers go to build\editor. They keep the path
rem they were made through, so they are made afresh only when the drive letter isn't the last build's (the
rem letter is kept in build\editor\drive.txt); otherwise MSBuild builds only what changed. The
rem DOTNET_* settings turn off the SDK's usage reporting and its first-run web certificate.
set DOTNET_CLI_TELEMETRY_OPTOUT=1
set DOTNET_NOLOGO=1
set DOTNET_GENERATE_ASPNET_CERTIFICATE=false
rem vcvarsall (for the 32-bit C++ parts above) sets Platform=x86, which MSBuild would take for the
rem editor too and build it 32-bit, with 2 GB of memory: too little for big levels. Clear it.
set Platform=
where dotnet >nul 2>nul || (echo Skipping the editor: the .NET 10 SDK is not installed & goto :done)
echo Building the editor ...
set "EDITORDRIVE="
if exist "%OBJ%\editor\drive.txt" set /p EDITORDRIVE=<"%OBJ%\editor\drive.txt"
if defined ALL set "EDITORDRIVE="
if /i not "%EDITORDRIVE%"=="%DRIVE%" if exist "%OBJ%\editor" rd /s /q "%OBJ%\editor"
if not exist "%OBJ%\editor" mkdir "%OBJ%\editor"
> "%OBJ%\editor\drive.txt" echo %DRIVE%
dotnet build "%ROOT%src\editor\RfaEditor\RfaEditor.csproj" -c Release -o "%OUT%\editor" --artifacts-path "%OBJ%\editor" -v q -nologo -nodeReuse:false >> "%LOG%" 2>&1 || goto :fail_unpopped
rem GuerrillaBuilder.exe, next to the editor: makes Guerrilla's world, HUD, vehicles, weapons and people
rem usable from your copy of Guerrilla. It took the place of four programs, whose files go from bin\editor.
for %%t in (GuerrillaWorld GuerrillaHud GuerrillaArsenal GuerrillaPeople) do for %%e in (exe dll deps.json runtimeconfig.json pdb) do if exist "%OUT%\editor\%%t.%%e" del /q "%OUT%\editor\%%t.%%e"
dotnet build "%ROOT%src\editor\GuerrillaBuilder\GuerrillaBuilder.csproj" -c Release -o "%OUT%\editor" --artifacts-path "%OBJ%\editor" -v q -nologo -nodeReuse:false >> "%LOG%" 2>&1 || goto :fail_unpopped
rem RfaLevels.exe: installs .rfalevel packages (custom levels and missions) without the editor
dotnet build "%ROOT%src\editor\RfaLevels\RfaLevels.csproj" -c Release -o "%OUT%\editor" --artifacts-path "%OBJ%\editor" -v q -nologo -nodeReuse:false >> "%LOG%" 2>&1 || goto :fail_unpopped
rem RfaEditorMcp.exe: MCP server for the editor
dotnet build "%ROOT%src\editor\RfaEditorMcp\RfaEditorMcp.csproj" -c Release -o "%OUT%\editor" --artifacts-path "%OBJ%\editor" -v q -nologo -nodeReuse:false >> "%LOG%" 2>&1 || goto :fail_unpopped

:done
cd /d "%HERE%"
subst %DRIVE% /d
echo Build OK: %SHOWN%
exit /b 0
:fail
popd
:fail_unpopped
:fail_unmapped
cd /d "%HERE%"
subst %DRIVE% /d
type "%LOG%"
echo BUILD FAILED (build\build.log)
exit /b 1
