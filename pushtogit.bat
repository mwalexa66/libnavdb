@echo off
setlocal EnableExtensions DisableDelayedExpansion

rem ============================================================================
rem pushtogit.bat - Stage, commit, and push libnavdb changes to GitHub
rem
rem Usage:
rem   pushtogit "Commit message describing your changes"
rem   pushtogit Commit message without quotes
rem   pushtogit                  (pushes already-committed local commits)
rem ============================================================================

cd /d "%~dp0"

rem Locate git executable (fallback to default Git for Windows install path)
set "GIT=git"
where git >nul 2>&1
if not errorlevel 1 goto :git_found
if exist "C:\Program Files\Git\cmd\git.exe" (
    set "GIT=C:\Program Files\Git\cmd\git.exe"
    goto :git_found
)
echo [ERROR] git not found in PATH or "C:\Program Files\Git\cmd\git.exe".
exit /b 1
:git_found

rem Show help if requested (avoid parenthesized blocks so special chars in %1 never break parsing)
if /i "%~1"=="-h" goto :usage
if /i "%~1"=="--help" goto :usage
if "%~1"=="/?" goto :usage

rem Collect commit message safely (supports parentheses, &, |, !, quotes, etc.)
set "MSG="
if "%~1"=="" goto :msg_done
if "%~2"=="" goto :msg_single
set "MSG=%*"
goto :msg_done
:msg_single
set "MSG=%~1"
:msg_done

rem Check if working tree has any uncommitted or untracked changes
set "HAS_CHANGES="
for /f "delims=" %%L in ('"%GIT%" status --porcelain') do set "HAS_CHANGES=1"

if not defined HAS_CHANGES goto :no_changes

if not defined MSG (
    echo [ERROR] Uncommitted changes detected, but no commit message was provided.
    echo.
    "%GIT%" status -s
    echo.
    goto :usage
)

echo === Staging changes ===
"%GIT%" status -s
"%GIT%" add -A
if errorlevel 1 (
    echo [ERROR] git add failed.
    exit /b 1
)

echo.
setlocal EnableDelayedExpansion
echo === Committing: "!MSG!" ===
"!GIT!" commit -m "!MSG!"
if errorlevel 1 (
    endlocal
    echo [ERROR] git commit failed.
    exit /b 1
)
endlocal
goto :do_push

:no_changes
echo Working tree is clean - no new changes to commit.

:do_push
echo.
echo === Pushing to remote ===
"%GIT%" rev-parse --abbrev-ref --symbolic-full-name @{u} >nul 2>&1
if errorlevel 1 (
    "%GIT%" push -u origin HEAD
) else (
    "%GIT%" push
)
if errorlevel 1 (
    echo [ERROR] git push failed.
    exit /b 1
)

echo.
echo === Done ===
"%GIT%" status -sb
exit /b 0

:usage
echo Usage: %~n0 "Commit message"
echo.
echo Examples:
echo   %~n0 "Add AIRAC cycle parser module (navdb_cycle)"
echo   %~n0 "Update Delphi and C++ wrappers"
echo   %~n0                  ^(push already-committed local commits^)
exit /b 1
