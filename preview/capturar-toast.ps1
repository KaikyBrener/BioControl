# Captura o painel com um toast do SweetAlert2 visível, num servidor de SIMULAÇÃO novo.
# Uso: powershell -File preview\capturar-toast.ps1 -Evento sucesso -Saida toast.png -Largura 1440 -Altura 800 [-Escuro] [-Tela operacao]
param(
  [string]$Evento = "inicio",
  [string]$Saida = "toast.png",
  [int]$Largura = 1440,
  [int]$Altura = 800,
  [string]$Tela = "operacao",
  [int]$Porta = 8110,
  [switch]$Escuro
)
$raiz = Split-Path -Parent $PSScriptRoot
$edge = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
$srv = Start-Process node -ArgumentList @("preview\servidor_teste.mjs", "--porta", "$Porta") -WorkingDirectory $raiz -PassThru -WindowStyle Hidden
Start-Sleep -Seconds 1
try {
  $perfil = Join-Path $env:TEMP ("bc-edge-" + [guid]::NewGuid())
  $tema = if ($Escuro) { "escuro" } else { "claro" }
  $url = "http://localhost:$Porta/preview/quadro-toast.html?w=$Largura&h=$Altura&tema=$tema&evento=$Evento&tela=$Tela"
  $opcoes = @("--headless=new", "--disable-gpu", "--hide-scrollbars", "--no-first-run", "--user-data-dir=$perfil",
              "--window-size=$([Math]::Max($Largura, 520)),$Altura", "--virtual-time-budget=20000", "--screenshot=$Saida", $url)
  $proc = Start-Process -FilePath $edge -ArgumentList $opcoes -PassThru -WindowStyle Hidden
  if (-not $proc.WaitForExit(60000)) { Stop-Process -Id $proc.Id -Force }
  Start-Sleep -Milliseconds 400
  Remove-Item -Recurse -Force $perfil -ErrorAction SilentlyContinue
} finally {
  Stop-Process -Id $srv.Id -Force -ErrorAction SilentlyContinue
}
