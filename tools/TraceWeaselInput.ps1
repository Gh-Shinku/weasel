# Capture only Weasel's input provider. No registry or IME settings are changed.
[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [ValidateSet('Start', 'Stop', 'Status')]
    [string]$Action
)

$ErrorActionPreference = 'Stop'
$sessionId = [System.Diagnostics.Process]::GetCurrentProcess().SessionId
$session = "WeaselInput-$sessionId"
$provider = '{59D20BBA-67DE-4C1B-A879-E2046FC20BB1}'
$traceDir = Join-Path $env:LOCALAPPDATA 'Weasel\InputTrace'
$activeFile = Join-Path $traceDir 'active.txt'

switch ($Action) {
    'Start' {
        New-Item -ItemType Directory -Force -Path $traceDir | Out-Null
        $stamp = Get-Date -Format 'yyyyMMdd-HHmmss-fff'
        $trace = Join-Path $traceDir "weasel-input-$stamp.etl"
        & logman.exe start $session -p $provider 0xffffffffffffffff 5 -o $trace -f bincirc -max 8 -ow -ets
        if ($LASTEXITCODE -ne 0) {
            throw 'Could not start the ETW session. If access was denied, run the command from an elevated PowerShell.'
        }
        Set-Content -LiteralPath $activeFile -Value $trace -Encoding utf8
        Write-Output $trace
    }
    'Stop' {
        & logman.exe stop $session -ets
        if ($LASTEXITCODE -ne 0) {
            throw 'Could not stop the ETW session.'
        }
        if (Test-Path -LiteralPath $activeFile) {
            $trace = Get-Content -LiteralPath $activeFile -TotalCount 1
            $xml = [IO.Path]::ChangeExtension($trace, '.xml')
            Write-Output $trace
            & tracerpt.exe $trace -of XML -o $xml -lr -y
            if ($LASTEXITCODE -eq 0) {
                Write-Output $xml
            }
        }
    }
    'Status' {
        & logman.exe query $session -ets
        if ($LASTEXITCODE -ne 0) {
            throw 'The Weasel input trace is not running.'
        }
    }
}
