@echo off
cd /d "%~dp0"
where py >nul 2>nul && (py -3 bleep_app.py) || (python bleep_app.py)
pause
