"""Compara modelos de separación sobre un mismo archivo. No integra nada en el plugin."""
import sys, time, traceback
from pathlib import Path

import static_ffmpeg
static_ffmpeg.add_paths()  # audio-separator necesita ffmpeg

import soundfile as sf
import torch
from audio_separator.separator import Separator

AQUI = Path(__file__).resolve().parent
MODELOS = AQUI / "modelos"
GENERALES = {
    "A_BS-RoFormer-SW_6stems": "BS-Roformer-SW.ckpt",
    "B_Demucs-ft_4stems": "htdemucs_ft.yaml",
    "C_voz_MelRoFormer_Kim": "vocals_mel_band_roformer.ckpt",
    "D_voz_MelRoFormer_becruily": "mel_band_roformer_vocals_becruily.ckpt",
}
BATERIA = "MDX23C-DrumSep-aufr33-jarredou.ckpt"


def separar(archivo, destino, modelo):
    destino.mkdir(parents=True, exist_ok=True)
    s = Separator(model_file_dir=str(MODELOS), output_dir=str(destino), output_format="WAV",
                  normalization_threshold=1.0,  # no bajar el nivel de los stems
                  use_soundfile=True)
    s.load_model(model_filename=modelo)
    inicio = time.time()
    salidas = [destino / Path(n).name for n in s.separate(str(archivo))]
    print(f"    {time.time() - inicio:.0f} s")
    del s
    if torch.cuda.is_available():
        torch.cuda.empty_cache()
    return salidas


def buscar(rutas, nombre):
    return next((r for r in rutas if f"({nombre})" in r.name.lower()), None)


def main():
    if len(sys.argv) != 2 or not Path(sys.argv[1]).is_file():
        sys.exit("Uso: arrastrá un archivo de audio sobre comparar.bat")
    archivo = Path(sys.argv[1]).resolve()
    salida = AQUI / "resultados" / archivo.stem
    print("GPU:", torch.cuda.get_device_name(0) if torch.cuda.is_available() else "NO DETECTADA (va a usar CPU, muy lento)")

    fallas, bateria = [], None
    for carpeta, modelo in GENERALES.items():
        print(f"\n== {carpeta}")
        try:
            rutas = separar(archivo, salida / carpeta, modelo)
            if carpeta.startswith("A_"):
                bateria = buscar(rutas, "drums")
        except Exception:
            traceback.print_exc()
            fallas.append(carpeta)

    if bateria:
        print("\n== E_bateria_detallada")
        try:
            destino = salida / "E_bateria_detallada"
            partes = separar(bateria, destino, BATERIA)
            kick = buscar(partes, "kick")
            if kick is None:
                raise RuntimeError("el modelo no devolvió el kick")
            todo, sr = sf.read(bateria, dtype="float32", always_2d=True)
            solo_kick, sr_kick = sf.read(kick, dtype="float32", always_2d=True)
            if sr != sr_kick or todo.shape != solo_kick.shape:
                raise RuntimeError("batería y kick no coinciden en largo o frecuencia")
            sf.write(destino / "top_loop_sin_kick.wav", todo - solo_kick, sr, subtype="FLOAT")
        except Exception:
            traceback.print_exc()
            fallas.append("E_bateria_detallada")
    else:
        fallas.append("E_bateria_detallada (no hubo stem de batería)")

    print("\nResultados en:", salida)
    print("Fallaron:", ", ".join(fallas) if fallas else "ninguno")


if __name__ == "__main__":
    main()
