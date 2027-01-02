# Instala StemsLab. Los modelos se bajan de su origen (1,1 GB) y se verifican.
$ErrorActionPreference = 'Stop'
$aqui = Split-Path -Parent $MyInvocation.MyCommand.Path
$destino = Join-Path $env:LOCALAPPDATA 'StemsLab'
$base = 'https://github.com/nomadkaraoke/python-audio-separator/releases/download/model-configs'
$modelos = @{
  'BS-Roformer-SW.ckpt'               = '24e7d35ee9c64415673d3fd33e06a67cac2c103c5df6267ba1576459c775916e'
  'MDX23C-DrumSep-aufr33-jarredou.ckpt' = 'd2a4aa53eb584d21eead358a4e66d1882ad182911be018f052b5da73be9096d0'
}

New-Item -ItemType Directory -Force "$destino\engine", "$destino\models" | Out-Null
Write-Host 'Copiando el motor...'
Copy-Item "$aqui\engine\*" "$destino\engine" -Recurse -Force
Copy-Item "$aqui\models\*.onnx" "$destino\models" -Force

foreach ($nombre in $modelos.Keys) {
  $archivo = "$destino\models\$nombre"
  if ((Test-Path $archivo) -and ((Get-FileHash $archivo -Algorithm SHA256).Hash -eq $modelos[$nombre])) { continue }
  Write-Host "Descargando $nombre ..."
  & curl.exe -L --fail --retry 3 -o "$archivo.tmp" "$base/$nombre"
  if ($LASTEXITCODE -ne 0) { throw "No se pudo descargar $nombre" }
  if ((Get-FileHash "$archivo.tmp" -Algorithm SHA256).Hash -ne $modelos[$nombre]) { throw "$nombre llego incompleto. Volve a correr instalar.bat" }
  Move-Item "$archivo.tmp" $archivo -Force
}

Write-Host 'Copiando el plugin (Windows va a pedir permiso de administrador)...'
$vst = Join-Path $env:CommonProgramFiles 'VST3'
$copia = "New-Item -ItemType Directory -Force '$vst' | Out-Null; Copy-Item -LiteralPath '$($aqui.Replace("'","''"))\StemsLab.vst3' -Destination '$vst' -Recurse -Force"
$cod = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($copia))
Start-Process powershell -Verb RunAs -Wait -ArgumentList '-NoProfile', '-EncodedCommand', $cod
if (-not (Test-Path "$vst\StemsLab.vst3")) { throw 'No se copio el plugin. Cerra Ableton y volve a probar.' }
Write-Host ''
Write-Host 'Listo. Abri Ableton Live, Settings > Plug-Ins > Rescan, y busca StemsLab.'
