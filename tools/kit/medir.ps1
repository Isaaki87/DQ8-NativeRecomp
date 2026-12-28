# SPDX-License-Identifier: Apache-2.0
# Mide AlchemyGS en este equipo y deja todo en la carpeta "resultados". No envia nada.
#   powershell -ExecutionPolicy Bypass -File medir.ps1            exactitud y llamadas (unos 30 a 60 minutos)
#   powershell -ExecutionPolicy Bypass -File medir.ps1 -Jugar     abre el juego y anota los tiempos hasta que cierres la ventana
#       -Modo original (por defecto)    la fluidez de PlayStation 2
#       -Modo pc -Fps 30|40|50|60       mas imagenes por segundo, al mismo ritmo de juego
param([switch]$Jugar, [ValidateSet("original", "pc")][string]$Modo = "original", [ValidateSet(30, 40, 50, 60)][int]$Fps = 60, [string]$Api = "auto", [string]$Escala = "1", [int]$Latencia = 60)
Set-Location $PSScriptRoot
New-Item -ItemType Directory -Force resultados | Out-Null
Get-CimInstance Win32_VideoController | Select-Object Name, DriverVersion | ConvertTo-Json | Out-File -Encoding utf8 resultados\equipo.json
if ($Jugar) {
    foreach ($f in "ISO\DQVIII.iso", "SLES_539.74.elf") { if (-not (Test-Path $f)) { Write-Host "Falta $f. Lee LEEME.md."; exit 1 } }
    $nombre = "${Modo}$(if ($Modo -eq 'pc') { $Fps })_${Api}_x${Escala}_$(Get-Date -Format 'HHmmss')"
    $extra = @("--modo", $Modo); if ($Modo -eq "pc") { $extra += @("--fps", "$Fps") }
    # La primera vez crea la partida; despues abre el titulo, para seguir la que haya sin tocarla.
    $extra += $(if (Test-Path partidas\kit) { @("--inicio", "titulo") } else { @("--inicio", "nueva", "--heroe", "Ally") })
    & ".\DQ8 Native Recomp.exe" jugar --elf SLES_539.74.elf --iso ISO\DQVIII.iso --perfil kit $extra --ventana --pantalla-completa --api $Api --escala $Escala --cache-shaders shaders --tiempos "resultados\tiempos_$nombre.txt" --medir-audio "resultados\audio_$nombre.txt" --latencia-audio $Latencia | Tee-Object "resultados\sesion_$nombre.txt"
    exit $LASTEXITCODE
}
function Ejecutar([string[]]$argumentos, [string]$salida) {
    # Rutas relativas y sin espacios: no hay que entrecomillarlas. El diario interno va a su fichero.
    $p = Start-Process .\alchemy_m1b.exe -ArgumentList $argumentos -RedirectStandardOutput "$salida.txt" -RedirectStandardError "$salida.log" -NoNewWindow -PassThru
    $null = $p.Handle; $p.WaitForExit(); $p.ExitCode
}
$trazas = @(Get-ChildItem trazas\*.gs -ErrorAction SilentlyContinue)
if ($trazas.Count -eq 0) { Write-Host "Faltan las trazas en la carpeta trazas. Lee LEEME.md."; exit 1 }
$lista = @(); foreach ($t in $trazas) { $lista += "--traza"; $lista += "trazas\$($t.Name)" }
$mal = 0
foreach ($api in "vulkan", "d3d12", "d3d11") {
    foreach ($orden in "con", "sin") {
        $extra = @(); if ($orden -eq "sin") { $extra = @("--sin-orden") }
        Write-Host "$api, $orden orden de pixel..."
        $codigo = Ejecutar (@("--api", $api) + $extra + $lista + @("--exigir-iguales", "--json", "resultados\m1b_${api}_$orden.json")) "resultados\m1b_${api}_$orden"  # 0 iguales; 2 la medida no vale (por ejemplo, la API no esta); otro, hay diferencias
        Write-Host ("  " + $(if ($codigo -eq 0) { "sin diferencias" } elseif ($codigo -eq 2) { $mal++; "no se pudo medir" } else { $mal++; "HAY DIFERENCIAS" }))
        foreach ($t in $trazas) { $null = Ejecutar (@("--api", $api) + $extra + @("--traza", "trazas\$($t.Name)", "--auditoria", "resultados\$($t.BaseName).$api.$orden.jsonl")) "resultados\auditoria" }
    }
}
Write-Host $(if ($mal) { "Terminado con $mal casos por revisar." } else { "Terminado: todo igual a la referencia." })
