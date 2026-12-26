@echo off
setlocal
rem Change this if your engine is somewhere else.
if "%UE_ROOT%"=="" set "UE_ROOT=D:\UE5\UE_5.7"

if not exist "%UE_ROOT%\Engine\Build\BatchFiles\RunUAT.bat" (
	echo Unreal Engine was not found at "%UE_ROOT%". Edit UE_ROOT at the top of this file.
	pause
	exit /b 1
)
call "%UE_ROOT%\Engine\Build\BatchFiles\RunUAT.bat" BuildPlugin -Plugin="%~dp0Source2Unreal.uplugin" -Package="%~dp0..\Source2Unreal-Built" -TargetPlatforms=Win64 -Rocket
if errorlevel 1 (echo. & echo The build failed, see the messages above.) else (echo. & echo Done: the built plugin is in Source2Unreal-Built, next to this folder.)
pause
