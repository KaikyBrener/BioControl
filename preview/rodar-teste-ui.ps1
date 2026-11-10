# Roda um teste de página do painel no Edge headless contra um servidor de SIMULAÇÃO novo
# (estado limpo a cada execução) e imprime o resultado.
# Uso: powershell -File preview\rodar-teste-ui.ps1 [-Pagina verificar-fluxo|verificar-largura] [-Porta 8095] [-Args "--prazo 30"]
param(
  [string]$Pagina = "verificar-fluxo",
  [int]$Porta = 8095,
  [string]$Extra = "",
  [string]$Consulta = "",
  [int]$OrcamentoMs = 90000,
  [int]$TempoLimiteMs = 170000
)
$raiz = Split-Path -Parent $PSScriptRoot
$edge = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
$argsNode = @("preview\servidor_teste.mjs", "--porta", "$Porta") + ($Extra -split ' ' | Where-Object { $_ })
$srv = Start-Process node -ArgumentList $argsNode -WorkingDirectory $raiz -PassThru -WindowStyle Hidden
Start-Sleep -Seconds 1
try {
  $perfil = Join-Path $env:TEMP ("bc-edge-" + [guid]::NewGuid())
  $out = Join-Path $env:TEMP ("bc-ui-" + [guid]::NewGuid() + ".html")
  $pr = Start-Process $edge -ArgumentList @("--headless=new", "--disable-gpu", "--user-data-dir=$perfil", "--virtual-time-budget=$OrcamentoMs", "--dump-dom", "http://localhost:$Porta/preview/$Pagina.html$Consulta") -PassThru -WindowStyle Hidden -RedirectStandardOutput $out -RedirectStandardError "$out.err"
  if (-not $pr.WaitForExit($TempoLimiteMs)) { Stop-Process -Id $pr.Id -Force }
  # O Edge pode soltar o arquivo de saída um instante depois de terminar: tenta ler algumas vezes.
  $texto = $null
  for ($i = 0; $i -lt 20 -and $null -eq $texto; $i++) {
    try { $texto = [System.IO.File]::ReadAllText($out, [System.Text.Encoding]::UTF8) } catch { Start-Sleep -Milliseconds 500 }
  }
  $texto -replace '(?s).*<pre id="resultado">', '' -replace '(?s)</pre>.*', '' -replace '&gt;', '>'
  Remove-Item -Recurse -Force $perfil -ErrorAction SilentlyContinue
  Remove-Item $out, "$out.err" -ErrorAction SilentlyContinue
} finally {
  Stop-Process -Id $srv.Id -Force -ErrorAction SilentlyContinue
}
