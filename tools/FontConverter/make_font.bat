@echo off
rem Drag a font file (.ttf) onto this file. It makes quotes.fnt next to it.
rem Needs Python (python.org, tick "Add python.exe to PATH" when installing).
cd /d "%~dp0"
if "%~1"=="" (
  echo Drag a .ttf font file onto make_font.bat
  pause
  exit /b
)
python -m pip install --quiet pillow
python make_font.py "%~1" quotes.txt 28
echo.
pause
