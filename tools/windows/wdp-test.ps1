<#
RailControl unter Windows (Cygwin-Build) starten, z.B. zum Testen des Win-Digipet-Imports.

  .\wdp-test.ps1 -Build                 RailControl bauen (beim ersten Mal und nach Aenderungen am Code)
  .\wdp-test.ps1                        vorhandene Instanz starten, Browser oeffnen
  .\wdp-test.ps1 -Reset -Serial /dev/ttyS4
                                        Datenbank sichern und leeren (frischer Import), Zentrale 10 wird
                                        eine Intellibox II an COM5 (/dev/ttyS4 = COM5, ttyS0 = COM1);
                                        ohne -Serial bleibt die virtuelle Zentrale
  .\wdp-test.ps1 -Zip C:\...\Projekt.zip
                                        frische Instanz mit virtueller Zentrale, Projekt importieren
                                        und Bericht speichern (LOESCHT die Datenbank ohne Sicherung)
  .\wdp-test.ps1 -Stop                  laufende Instanz beenden

Die Instanz liegt in -Dir, Standard: Ordner wdp-test neben dem Repository.
#>
param(
	[string]$Zip,
	[int]$Port = 8082,
	[string]$Dir,
	[string]$Serial,
	[switch]$Build,
	[switch]$Stop,
	[switch]$Reset,
	[switch]$NoBrowser
)
$ErrorActionPreference = 'Stop'
$bash = 'C:\cygwin64\bin\bash.exe'
if (-not (Test-Path $bash)) { throw 'Cygwin fehlt, siehe tools\windows\README.md' }
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
if (-not $Dir) { $Dir = Join-Path (Split-Path $repo) 'wdp-test' }
function ConvertTo-CygPath([string]$p) { & C:\cygwin64\bin\cygpath.exe -u $p }
$cRepo = ConvertTo-CygPath $repo

function Open-Ui {
	for ($i = 0; $i -lt 15; $i++) {
		try { Invoke-WebRequest "http://localhost:$Port/" -TimeoutSec 2 -UseBasicParsing | Out-Null; break } catch { Start-Sleep 1 }
	}
	Write-Host "Weboberflaeche: http://localhost:$Port/  (beenden mit .\wdp-test.ps1 -Stop)"
	if (-not $NoBrowser) { Start-Process "http://localhost:$Port/" }
}

if ($Build) {
	& $bash -lc 'cd "$1" && make -j$(nproc)' _ $cRepo
	exit $LASTEXITCODE
}
if ($Stop) {
	& C:\cygwin64\bin\curl.exe -s -m 5 -o NUL "http://localhost:$Port/?cmd=shutdown"
	exit 0
}
if (-not (Test-Path (Join-Path $repo 'railcontrol.exe'))) { throw 'railcontrol.exe fehlt, erst .\wdp-test.ps1 -Build' }
New-Item -ItemType Directory -Force $Dir | Out-Null
$cDir = ConvertTo-CygPath $Dir

if ($Reset) {
	& $bash -lc 'cd "$1" && tools/windows/reset-instance.sh "$2" "$3" "$4"' _ $cRepo $cDir $Port $Serial
	if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
if ($Zip) {
	if (-not (Test-Path $Zip)) { throw "ZIP nicht gefunden: $Zip" }
	$cZip = ConvertTo-CygPath (Resolve-Path $Zip).Path
	& $bash -lc 'cd "$1" && tools/wdp_import_test.sh "$2" "$3" "$4"' _ $cRepo $cDir $Port $cZip
	if ($LASTEXITCODE) { exit $LASTEXITCODE }
	Write-Host "Importbericht: $Dir\import_report.txt"
	Open-Ui
	exit 0
}
if (-not (Test-Path (Join-Path $Dir 'railcontrol.sqlite'))) {
	# first start: empty instance
	& $bash -lc 'cd "$1" && tools/windows/reset-instance.sh "$2" "$3" "$4"' _ $cRepo $cDir $Port $Serial
	if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
& $bash -lc 'curl -s -m 2 -o /dev/null "http://localhost:$3/" || { cd "$2" && exec "$1/railcontrol" -d --config=railcontrol.conf; }' _ $cRepo $cDir $Port
Open-Ui
