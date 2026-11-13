@echo off
rem Dedicated server for FPSGame (no window, no player). Needs Unreal Engine 5.8 installed.
rem It registers itself with the FPSBackend server browser / matchmaking service.
rem Usage: StartServer.bat [port] [backend url] [server name]
rem Players join with:  Servers  then  JoinServer 1,  or  FindMatch,  or  Join <this PC's IP>
rem UDP port 7777 (or the chosen port) must be allowed in the firewall.

set ENGINE=D:\C disk\Unreal Engine\UE_5.8
set PORT=7777
set BACKEND=http://192.168.10.226:8080
set NAME=%COMPUTERNAME% server
if not "%~1"=="" set PORT=%~1
if not "%~2"=="" set BACKEND=%~2
if not "%~3"=="" set NAME=%~3

echo Starting FPSGame dedicated server "%NAME%" on port %PORT% (backend %BACKEND%) ...
echo Close this window to stop the server.
"%ENGINE%\Engine\Binaries\Win64\UnrealEditor.exe" "%~dp0FPSGame.uproject" /Game/Maps/TestMap -server -log -port=%PORT% -nosound "-Backend=%BACKEND%" "-ServerName=%NAME%"
