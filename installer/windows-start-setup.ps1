# Entry point for double-clicking setup.exe. Keep startup errors visible.
param([string]$Source = '', [switch]$Latest, [ValidateSet('', 'ru', 'en')][string]$Language = '')
$ErrorActionPreference = 'Stop'
$logFile = Join-Path ([IO.Path]::GetTempPath()) ('LocalBox-setup-' + [DateTime]::Now.ToString('yyyyMMdd-HHmmss') + '-' + [guid]::NewGuid().ToString('N') + '.log')
$encoding = [Text.UTF8Encoding]::new($true)
try {
    if (-not $Source) { $Source = Split-Path $PSScriptRoot -Parent }
    $Source = [IO.Path]::GetFullPath($Source)
    [IO.File]::WriteAllText($logFile, "LocalBox setup startup`r`nSource: $Source`r`nPowerShell: $($PSVersionTable.PSVersion)`r`n", $encoding)
    # Explorer and an existing command prompt can have different current folders.
    Set-Location -LiteralPath $Source
    [Environment]::CurrentDirectory = $Source
    $arguments = @{Source=$Source}
    if ($Latest) { $arguments.Latest = $true }
    if ($Language) { $arguments.Language = $Language }
    & (Join-Path $Source 'installer/windows-ui.ps1') @arguments
    [IO.File]::AppendAllText($logFile, "Setup window closed normally.`r`n", $encoding)
    exit 0
} catch {
    $failure = $_
    try {
        [IO.File]::AppendAllText($logFile, ($failure | Out-String) + "`r`n" + $failure.ScriptStackTrace, $encoding)
    } catch { }
    $russian = $Language -eq 'ru' -or ($Language -ne 'en' -and ($env:LOCALBOX_LANGUAGE -eq 'ru' -or [Globalization.CultureInfo]::CurrentUICulture.TwoLetterISOLanguageName -eq 'ru'))
    $message = if ($russian) { "Не удалось открыть установщик LocalBox." } else { "Could not open LocalBox setup." }
    $message += "`r`n`r`n" + $failure.Exception.Message + "`r`n`r`n" + $(if ($russian) { 'Журнал: ' } else { 'Log: ' }) + $logFile
    Write-Output $message
    try {
        Add-Type -AssemblyName System.Windows.Forms
        [void][Windows.Forms.MessageBox]::Show($message, 'LocalBox', [Windows.Forms.MessageBoxButtons]::OK, [Windows.Forms.MessageBoxIcon]::Error)
    } catch {
        # NSIS displays its own message if the desktop dialog is unavailable.
        exit 2
    }
    exit 1
}
