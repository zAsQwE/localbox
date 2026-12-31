# Windows 10/11 x64, PowerShell 5.1. Общий код для setup.exe и install.bat.
param([string]$Root = '', [string]$OptionsFile = '', [switch]$Prompt, [switch]$Cli)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'windows-i18n.ps1')
$OutputEncoding = [Text.UTF8Encoding]::new($false)
try { [Console]::InputEncoding = $OutputEncoding } catch { }
try { [Console]::OutputEncoding = $OutputEncoding } catch { }
Use-LocalBoxConsoleFont
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
$env:PYTHONUTF8 = '1'
$env:PYTHONIOENCODING = 'utf-8'
if (-not $Root) { $Root = Split-Path $PSScriptRoot -Parent }
$Root = [IO.Path]::GetFullPath($Root)
$piperVoices = @(Get-LocalBoxPiperVoices)
$options = @{language = $env:LOCALBOX_LANGUAGE; runtime = (Join-Path $Root 'runtime'); tts = 'piper'; voices = 'ru_RU-denis-medium'; game = ''; tmp3_game = ''; cheat_content = $null; dodo = '0'}
if ($OptionsFile) {
    foreach ($line in Get-Content -LiteralPath $OptionsFile) {
        if ($line -match '^([^;\[=]+)=(.*)$') { $options[$matches[1].Trim()] = $matches[2] }
    }
}
if (-not $options.ContainsKey('trust')) { $options.trust = '0' }
$runAfter = $false
if ($Cli) {
    $usage = @(
        'install.bat [--console] [--language ru|en] [--runtime DIR] [--tts piper|silero|both|none] [--voices ru_RU-denis-medium,ru_RU-irina-medium]',
        '            [--game JACKBOX10_DIR] [--dodo] [--cheat-content GAMES_DIR] [--tmp3-game TMP3_DIR] [--trust|--no-trust] [--server-url IP|auto] [--run]'
    )
    $cliArgs = @([regex]::Matches([string]$env:LOCALBOX_CLI_ARGS, '"([^"]*)"|(\S+)') | ForEach-Object {
        if ($_.Groups[1].Success) { $_.Groups[1].Value } else { $_.Groups[2].Value }
    })
    $withValue = @{'--language' = 'language'; '--runtime' = 'runtime'; '--tts' = 'tts'; '--voices' = 'voices'; '--game' = 'game';
                   '--cheat-content' = 'cheat_content'; '--tmp3-game' = 'tmp3_game'; '--server-url' = 'server_url'}
    for ($index = 0; $index -lt $cliArgs.Count; $index++) {
        $argument = $cliArgs[$index]
        if ($argument -in @('--help', '-h', '/?')) { $usage | ForEach-Object { Write-Host $_ }; exit 0 }
        elseif ($withValue.ContainsKey($argument)) {
            if ($index + 1 -ge $cliArgs.Count) { Write-Host (T 'Не указано значение для {0}' -Values @($argument)); $usage | ForEach-Object { Write-Host $_ }; exit 2 }
            $index++
            $options[$withValue[$argument]] = $cliArgs[$index]
            if ($argument -eq '--game') { $options.dodo = '1' }
        }
        elseif ($argument -eq '--console') { $Prompt = $true }
        elseif ($argument -eq '--dodo') { $options.dodo = '1' }
        elseif ($argument -eq '--ru') { } # compatibility with old setup scripts
        elseif ($argument -eq '--trust') { $options.trust = '1' }
        elseif ($argument -eq '--no-trust') { $options.trust = '0' }
        elseif ($argument -eq '--run') { $runAfter = $true }
        else { Write-Host (T 'Неизвестный аргумент: {0}' -Values @($argument)); $usage | ForEach-Object { Write-Host $_ }; exit 2 }
    }
    if ($options.language -and $options.language -notin @('ru', 'en')) { Write-Host 'Language must be ru or en'; exit 2 }
    if ($options.tts -notin @('piper', 'silero', 'both', 'none')) { Write-Host (T 'TTS для Windows: piper, silero, both или none.'); exit 2 }
    $known = $piperVoices.Id
    if ($options.tts -in @('piper', 'both') -and (@($options.voices.Split(',') | Where-Object { $_ -notin $known }).Count -gt 0)) {
        Write-Host (T 'Голоса Piper: {0}' -Values @(($known -join ', '))); exit 2
    }
}
Set-LocalBoxLanguage $options.language
if ($Prompt) {
    do { $answer = Read-Host 'Language / Язык: [1] Русский  [2] English (Enter = system)' } while ($answer -and $answer -notin @('1', '2'))
    if ($answer) { Set-LocalBoxLanguage (@('ru', 'en')[[int]$answer - 1]) }
    Write-Host (T 'LocalBox — установка в текущую папку. Для выбора папки приложения используйте setup.exe.')
    $answer = Read-Host (T 'Папка зависимостей [{0}]' -Values @(($($options.runtime))))
    if ($answer) { $options.runtime = $answer }
    do { $answer = Read-Host (T 'TTS: 1 Piper, 2 Silero, 3 Оба, 4 Без озвучки [1]') } while ($answer -and $answer -notin @('1', '2', '3', '4'))
    if (-not $answer) { $answer = '1' }
    $options.tts = @('piper', 'silero', 'both', 'none')[[int]$answer - 1]
    if ($options.tts -in @('piper', 'both')) {
        $voiceNumbers = @(for ($i = 0; $i -lt $piperVoices.Count; $i++) {
            $number = $i + 1
            Write-Host ('[{0}] {1}' -f $number, $piperVoices[$i].($env:LOCALBOX_LANGUAGE))
            [string]$number
        })
        do { $answer = Read-Host (T 'Номера через запятую [1]') } while ($answer -and @($answer.Split(',') | Where-Object { $_ -notin $voiceNumbers }).Count)
        if (-not $answer) { $answer = '1' }
        $options.voices = (($answer.Split(',') | ForEach-Object { $piperVoices[[int]$_ - 1].Id }) -join ',')
    }
    $options.game = Read-Host (T 'Папка Jackbox Party Pack 10 (Enter — без поддержки Додо Ре Ми)')
    if ($options.game) { $options.dodo = '1' }
    $options.tmp3_game = Read-Host (T 'Папка Trivia Murder Party 3 (Enter — не устанавливать патч)')
    $options.cheat_content = Read-Host (T 'Папка с играми для читов (Enter — поиск в Steam)')
    $answer = Read-Host (T 'IP сервера (Enter — определять автоматически при каждом запуске)')
    $options.server_url = if ($answer) { $answer } else { 'auto' }
    $answer = Read-Host (T 'Добавить CA LocalBox в систему? Без этого — CA-файл для игры [y/N]')
    $options.trust = if ($answer -match '^[yYдД]$') { '1' } else { '0' }
}
$options.language = $env:LOCALBOX_LANGUAGE
if (-not $options.runtime) { $options.runtime = Join-Path $Root 'runtime' }
$runtime = [IO.Path]::GetFullPath($options.runtime)
$cache = Join-Path $runtime 'downloads'
New-Item -ItemType Directory -Force -Path $cache | Out-Null
$logfile = Join-Path $Root 'install.log'

function Download-File([string]$Url, [string]$File, [string]$Hash = '') {
    if ((Test-Path -LiteralPath $File) -and $Hash -and ((Get-FileHash -LiteralPath $File -Algorithm SHA256).Hash -eq $Hash)) { return }
    Write-Host (T 'Загрузка: {0}' -Values @(($Url)))
    $temporary = "$File.part"
    try {
        $client = New-Object Net.WebClient
        $client.Headers.Add('User-Agent', 'LocalBox-Setup')
        $client.DownloadFile($Url, $temporary)
        if ((Get-Item -LiteralPath $temporary).Length -eq 0) { throw (T 'Скачан пустой файл: {0}' -Values @(($Url))) }
        if ($Hash -and ((Get-FileHash -LiteralPath $temporary -Algorithm SHA256).Hash -ne $Hash)) { throw (T 'Не совпала SHA-256: {0}' -Values @(($Url))) }
        Move-Item -LiteralPath $temporary -Destination $File -Force
    } finally {
        if ($client) { $client.Dispose() }
        if (Test-Path -LiteralPath $temporary) { Remove-Item -LiteralPath $temporary }
    }
}

function Run-SignedInstaller([string]$File, [string]$Arguments, [bool]$Elevate = $false) {
    $signature = Get-AuthenticodeSignature -LiteralPath $File
    if ($signature.Status -ne 'Valid') { throw (T 'Не удалось проверить цифровую подпись {0}' -Values @(($File))) }
    if ($Elevate) { $process = Start-Process -FilePath $File -ArgumentList $Arguments -Verb RunAs -Wait -PassThru }
    else { $process = Start-Process -FilePath $File -ArgumentList $Arguments -Wait -PassThru }
    if ($process.ExitCode -notin @(0, 3010, 1641, 1638)) { throw (T 'Установщик {0} завершился с кодом {1}' -Values @(($File), ($($process.ExitCode)))) }
}

$previous = @{}
$pathsFile = Join-Path $Root 'launcher\install-paths.json'
if (Test-Path -LiteralPath $pathsFile) {
    $saved = Get-Content -LiteralPath $pathsFile -Raw -Encoding UTF8 | ConvertFrom-Json
    foreach ($property in $saved.PSObject.Properties) { $previous[$property.Name] = $property.Value }
}
. (Join-Path $PSScriptRoot 'windows-discovery.ps1')
. (Join-Path $PSScriptRoot 'windows-node.ps1')

try {
    Start-Transcript -Path $logfile -Append | Out-Null
    if (-not [Environment]::Is64BitOperatingSystem) { throw (T 'Нужна 64-битная Windows 10 или 11.') }
    Write-Host (T 'Приложение: {0}' -Values @(($Root)))
    Write-Host (T 'Зависимости: {0}' -Values @(($runtime)))
    if ($options.game) {
        $game = [IO.Path]::GetFullPath($options.game)
        $foundSongs = $false
        foreach ($candidate in @((Join-Path $game 'games\NopusOpus\songs'), (Join-Path $game 'NopusOpus\songs'), (Join-Path $game 'songs'), $game)) {
            if (Test-Path -LiteralPath $candidate -PathType Container) {
                foreach ($folder in Get-ChildItem -LiteralPath $candidate -Directory) {
                    if (Get-ChildItem -LiteralPath $folder.FullName -Filter 'backing*.ogg' -File) { $foundSongs = $true; break }
                }
            }
            if ($foundSongs) { break }
        }
        if (-not $foundSongs) { throw (T 'В указанной папке Jackbox 10 не найдена музыка games\NopusOpus\songs\<песня>\backing*.ogg.') }
    }
    if ($options.tmp3_game) {
        foreach ($relative in @('TMP3.exe', 'TMP3\Binaries\Win64\TMP3-Win64-Shipping.exe')) {
            if (-not (Test-Path -LiteralPath (Join-Path $options.tmp3_game $relative) -PathType Leaf)) {
                throw (T 'Выберите папку Trivia Murder Party 3 с TMP3.exe или снимите галочку патча.')
            }
        }
    }
    $python = Find-Python
    if (-not $python) {
        $pythonInstaller = Join-Path $cache 'python-3.12.10-amd64.exe'
        Download-File 'https://www.python.org/ftp/python/3.12.10/python-3.12.10-amd64.exe' $pythonInstaller
        $pythonTarget = Join-Path $runtime 'python'
        Run-SignedInstaller $pythonInstaller "/quiet InstallAllUsers=0 TargetDir=`"$pythonTarget`" Include_launcher=0 Include_test=0 Include_doc=0 Include_tcltk=1 Include_pip=1 Shortcuts=0 PrependPath=0"
        $python = Find-Python
        if (-not $python) { throw (T 'Python с tkinter не найден после установки.') }
    }
    Write-Host "Python: $python"
    $nodeTools = Ensure-Node
    Write-Host (T 'Использую Node.js: {0}' -Values @(($($nodeTools.node))))
    $ffmpeg = Find-WorkingTool 'ffmpeg.exe' @($previous.ffmpeg, (Join-Path $runtime 'ffmpeg\bin\ffmpeg.exe')) @('-version')
    if (-not $ffmpeg) {
        # Сборки Gyan с GitHub (официальное зеркало gyan.dev): SHA-256 из digest файла Release.
        $release = Invoke-RestMethod -Uri 'https://api.github.com/repos/GyanD/codexffmpeg/releases/latest' -Headers @{'User-Agent' = 'LocalBox-Setup'}
        $asset = $release.assets | Where-Object { $_.name -match '^ffmpeg-[0-9.]+-essentials_build\.zip$' } | Select-Object -First 1
        if (-not $asset -or $asset.digest -notmatch '^sha256:([a-fA-F0-9]{64})$' -or
            -not ([string]$asset.browser_download_url).StartsWith('https://github.com/GyanD/codexffmpeg/releases/download/', [StringComparison]::Ordinal)) {
            throw (T 'Не найдена SHA-256 ffmpeg.')
        }
        $hash = $matches[1]
        $archive = Join-Path $cache $asset.name
        Download-File $asset.browser_download_url $archive $hash
        $stage = Join-Path $cache 'ffmpeg-extracted'
        Expand-Archive -LiteralPath $archive -DestinationPath $stage -Force
        $exe = Get-ChildItem -LiteralPath $stage -Filter ffmpeg.exe -Recurse | Select-Object -First 1
        if (-not $exe) { throw (T 'ffmpeg.exe отсутствует в архиве.') }
        New-Item -ItemType Directory -Force -Path (Join-Path $runtime 'ffmpeg') | Out-Null
        Copy-Item -Path (Join-Path $exe.Directory.Parent.FullName '*') -Destination (Join-Path $runtime 'ffmpeg') -Recurse -Force
        $ffmpeg = Join-Path $runtime 'ffmpeg\bin\ffmpeg.exe'
    }
    $gitCandidates = @($previous.git, (Join-Path $runtime 'git\cmd\git.exe'))
    foreach ($base in @($env:ProgramFiles, $env:LOCALAPPDATA)) {
        if ($base) { $gitCandidates += Join-Path $base 'Git\cmd\git.exe'; $gitCandidates += Join-Path $base 'Programs\Git\cmd\git.exe' }
    }
    $git = Find-WorkingTool 'git.exe' $gitCandidates
    if (-not $git) {
        $release = Invoke-RestMethod -Uri 'https://api.github.com/repos/git-for-windows/git/releases/latest' -Headers @{'User-Agent' = 'LocalBox-Setup'}
        $asset = $release.assets | Where-Object { $_.name -match '^MinGit-[0-9.]+-64-bit.zip$' } | Select-Object -First 1
        if (-not $asset -or $asset.digest -notmatch '^sha256:([a-fA-F0-9]{64})$') { throw (T 'Не найдена официальная сборка MinGit с SHA-256.') }
        $hash = $matches[1]
        $archive = Join-Path $cache $asset.name
        Download-File $asset.browser_download_url $archive $hash
        Expand-Archive -LiteralPath $archive -DestinationPath (Join-Path $runtime 'git') -Force
        $git = Join-Path $runtime 'git\cmd\git.exe'
    }
    # MinGit не включает openssl.exe; mkcert создаёт локальные TLS-сертификаты без установки CA.
    $openssl = Find-WorkingTool 'openssl.exe' @($previous.openssl, (Join-Path (Split-Path (Split-Path $git -Parent) -Parent) 'usr\bin\openssl.exe')) @('version')
    $mkcert = Find-WorkingTool 'mkcert.exe' @($previous.mkcert, (Join-Path $runtime 'bin\mkcert.exe')) @('-version')
    if (-not $openssl -and -not $mkcert) {
        $mkcert = Join-Path $runtime 'bin\mkcert.exe'
        New-Item -ItemType Directory -Force -Path (Split-Path $mkcert -Parent) | Out-Null
        Download-File 'https://github.com/FiloSottile/mkcert/releases/download/v1.4.4/mkcert-v1.4.4-windows-amd64.exe' $mkcert
    }
    if ($mkcert) {
        & $mkcert -version
        if ($LASTEXITCODE -ne 0) { throw (T 'Не запускается mkcert.') }
    }
    if ($options.tts -in @('piper', 'both')) {
        $system64 = "$env:SystemRoot\System32"
        if (-not [Environment]::Is64BitProcess) { $system64 = "$env:SystemRoot\Sysnative" }
        if (-not (Test-Path -LiteralPath "$system64\vcruntime140_1.dll")) {
            $vc = Join-Path $cache 'vc_redist.x64.exe'
            Download-File 'https://aka.ms/vs/17/release/vc_redist.x64.exe' $vc
            Run-SignedInstaller $vc '/install /quiet /norestart' $true
        }
    }
    $env:PATH = "$runtime\bin;$runtime\node;$runtime\git\cmd;$runtime\git\ucrt64\bin;$runtime\git\mingw64\bin;$runtime\ffmpeg\bin;$env:PATH"
    foreach ($tool in @($nodeTools.node, $nodeTools.npm, $git, $ffmpeg, $openssl, $mkcert)) {
        if ($tool) { $env:PATH = (Split-Path $tool -Parent) + ';' + $env:PATH }
    }
    $manifest = Join-Path $Root 'launcher\install-paths.json'
    $previous.runtime = $runtime; $previous.python = $python
    $previous.node = $nodeTools.node; $previous.npm = $nodeTools.npm
    $previous.npm_cli = $nodeTools.npm_cli
    $previous.git = $git; $previous.ffmpeg = $ffmpeg
    $previous.openssl = $openssl; $previous.mkcert = $mkcert
    $previous | ConvertTo-Json | Set-Content -LiteralPath $manifest -Encoding UTF8
    $installArgs = @((Join-Path $Root 'installer\install.py'), '--target', $Root, '--runtime', $runtime,
                         '--tts', $options.tts, '--voices', $options.voices, '--language', $options.language, '--skip-system-deps')
        if ($null -ne $options.cheat_content) { $installArgs += ('--cheat-content=' + $options.cheat_content) }
        if ($options.tmp3_game) { $installArgs += @('--tmp3-game', $options.tmp3_game) }
        if ($options.game) { $installArgs += @('--game', $options.game) }
        if ($options.dodo -eq '1') { $installArgs += '--dodo' }
        if ($options.trust -eq '1') { $installArgs += '--trust' }
        if ($options.server_url) { $installArgs += @('--server-url', $options.server_url) }
    & $python @installArgs
    $status = $LASTEXITCODE
    if ($status -ne 0) { throw (T 'Установка не завершена (код {0}). Журнал: {1}' -Values @(($status), ($logfile))) }
    Write-Host (T 'LocalBox установлен. Запуск: start-server.bat')
    Stop-Transcript | Out-Null
    if ($runAfter) { & (Join-Path $Root 'start-server.bat') '--gui'; exit $LASTEXITCODE }
    exit 0
} catch {
    Write-Host (T 'Установка не завершена: {0}' -Values @(($_)))
    Write-Host (T 'Журнал: {0}' -Values @(($logfile)))
    try { Stop-Transcript | Out-Null } catch {}
    exit 1
}
