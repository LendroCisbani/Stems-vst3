# Stems Capture (módulo 0)

VST3 mínimo: deja pasar el audio y lo captura a WAV 32 bits float. **No separa stems todavía.**

## Compilar para Windows con GitHub Actions
1. Creá un repositorio y subí el contenido de esta carpeta (incluida `.github`) a la raíz.
2. Pestaña Actions > "VST3 Windows" > esperá el resultado.
3. Bajá el artefacto `StemsCapture-VST3-Windows`.
4. Copiá la carpeta `Stems Capture.vst3` completa a `C:\Program Files\Common Files\VST3`.
5. Live > Settings > Plug-Ins > activá la carpeta VST3 del sistema > Rescan.

## Probar
Insertalo en una pista de audio, apretá "Capturar", dale Play y después Stop.
El WAV queda en `Documentos\StemsCapture`. Desactivá el loop de Live.

## Estado
Probado en Linux: compila y pasa pluginval (nivel 5).
Sin probar: compilación en Windows, Ableton Live, y la grabación del WAV en un host real.

## Licencias
JUCE 8 (AGPLv3 o licencia de JUCE) y el VST3 SDK que trae incluido. Revisalas antes de distribuir.
