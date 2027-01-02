# StemsLab

VST3 para Ableton Live 12 (Windows) que separa una canción o una parte en stems, en tu PC.
Plugin y motor en C++ (JUCE + ONNX Runtime). No requiere Python.

## Instalar
1. En GitHub: Actions > última ejecución con tilde verde > Artifacts > `StemsLab-Windows`.
2. Descomprimí todo, cerrá Ableton y abrí `instalar.bat` (la primera vez descarga 1,1 GB).
3. En Live: Settings > Plug-Ins > Rescan. Buscá **StemsLab**.

Después de instalar no necesita Internet. Mantené actualizado el driver de NVIDIA.

## Usar
Poné StemsLab en una pista de audio, arrastrá la canción a la ventana del plugin, marcá una parte
(doble clic = todo), tildá los stems y tocá Separar. Escuchar solo suena dentro del plugin.
Arrastrá cada stem a una pista, o usá Exportar.

## Stems y límites
| Stem | Origen |
|---|---|
| Kick, Snare, Hi-hat, Toms, Platillos | MDX23C DrumSep sobre la batería. Clap no es un stem aparte |
| Top loop | Batería menos el kick |
| Drums, Bass, Vocal, Guitarra, Piano, Synths y otros | BS-RoFormer SW. No hay stem de sintes puro |

El proceso es a 44,1 kHz; se devuelve a la frecuencia original (sin recuperar nada por encima de 22 kHz).

## Modelos y licencias
Los pesos se descargan de [python-audio-separator](https://github.com/nomadkaraoke/python-audio-separator);
este repositorio no los incluye (`models/*.onnx` solo describe la red). No se encontró una licencia clara
para ninguno de los dos: **solo para uso personal**.
JUCE (AGPLv3 o licencia comercial), ONNX Runtime (MIT), bibliotecas CUDA de NVIDIA (su licencia).

## Regenerar los grafos (solo desarrollo)
`tools/exportar_grafos.py` los genera a partir de los modelos originales.
