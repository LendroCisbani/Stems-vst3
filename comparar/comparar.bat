@echo off
cd /d "%~dp0"
if not exist .venv\listo (
  py -3.11 -m venv .venv || goto error
  .venv\Scripts\python -m pip install --upgrade pip || goto error
  .venv\Scripts\python -m pip install torch --index-url https://download.pytorch.org/whl/cu126 || goto error
  .venv\Scripts\python -m pip install "audio-separator[gpu]" static-ffmpeg || goto error
  echo ok> .venv\listo
)
.venv\Scripts\python comparar.py %1
pause
exit /b
:error
echo Fallo la instalacion. Copia el mensaje de arriba.
pause
