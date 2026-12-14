@echo off
rem Launch.ps1 opens this through Explorer so HP2VR.exe and Game.exe run without admin rights:
rem SteamVR cannot read an elevated app's eye textures, and an elevated game ignores the companion's keys.
cd /d "%~dp0"
start "HP2VR" /min cmd /c "HP2VR.exe > HP2VR.log"
timeout /t 1 /nobreak >nul
start "" /d "%~dp0..\system" "%~dp0..\system\Game.exe" -ini=HP2ControlsVR.ini -windowed
