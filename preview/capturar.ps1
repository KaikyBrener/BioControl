# Captura uma tela do painel com o Edge headless (conferência visual), via preview/quadro.html.
# Uso: powershell -File preview\capturar.ps1 -Tela visao -Saida tela.png -Largura 1440 -Altura 1000 [-Escuro] [-Porta 8080]
param(
  [string]$Tela = "visao",
  [string]$Saida = "tela.png",
  [int]$Largura = 1440,
  [int]$Altura = 1000,
  [int]$Porta = 8080,
  [switch]$Escuro
)
$edge = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
$perfil = Join-Path $env:TEMP ("bc-edge-" + [guid]::NewGuid())
$tema = if ($Escuro) { "escuro" } else { "claro" }
$url = "http://localhost:$Porta/preview/quadro.html?w=$Largura&h=$Altura&tema=$tema&tela=$Tela"
$opcoes = @("--headless=new", "--disable-gpu", "--hide-scrollbars", "--no-first-run",
            "--user-data-dir=$perfil", "--window-size=$([Math]::Max($Largura, 520)),$Altura",
            "--virtual-time-budget=5000", "--screenshot=$Saida", $url)
$proc = Start-Process -FilePath $edge -ArgumentList $opcoes -PassThru -WindowStyle Hidden
if (-not $proc.WaitForExit(30000)) { Stop-Process -Id $proc.Id -Force }
Remove-Item -Recurse -Force $perfil -ErrorAction SilentlyContinue
