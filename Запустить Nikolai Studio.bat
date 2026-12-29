@echo off
chcp 65001 >nul
cd /d "%~dp0"
set "PYW=C:\Users\oladik\AppData\Local\Programs\Python\Python310\pythonw.exe"
if exist "%PYW%" (
    start "" "%PYW%" "%~dp0nikolai_studio.py"
) else (
    start "" pythonw.exe "%~dp0nikolai_studio.py"
)
