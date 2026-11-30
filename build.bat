@echo off
setlocal
rem Build Mania-Bongo-Cat-10K into dist\ as a single Win32 + GDI+ executable.
rem Requires MinGW-w64 g++ (any recent 64-bit build).

set "ROOT=%~dp0"
set "OUT=%ROOT%dist\Mania-Bongo-Cat-10K"
set "CXX=g++"
where g++ >nul 2>nul || set "CXX=C:\Program Files\mingw64\bin\g++.exe"
"%CXX%" --version >nul 2>nul || (echo [error] g++ not found, install MinGW-w64 or edit CXX & exit /b 1)

if not exist "%OUT%\assets" mkdir "%OUT%\assets"

"%CXX%" -std=c++17 -O2 -Wall -Wextra -municode -mwindows ^
    "%ROOT%src\main.cpp" -o "%OUT%\Mania-Bongo-Cat-10K.exe" ^
    -static -lgdiplus -lgdi32 -luser32 -lshell32 -lole32
if errorlevel 1 (echo [error] build failed & exit /b 1)

del /q "%OUT%\assets\*.png" >nul 2>nul
for %%g in (base left_left left_right right_left right_right left_tail right_tail) do (
    copy /y "%ROOT%assets\%%g*.png" "%OUT%\assets\" >nul
)

"%OUT%\Mania-Bongo-Cat-10K.exe" --write-config
if errorlevel 1 (echo [error] could not write config.txt & exit /b 1)

echo Built: %OUT%
exit /b 0
