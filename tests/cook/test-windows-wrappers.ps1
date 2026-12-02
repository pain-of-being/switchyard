$ErrorActionPreference = 'Stop'
$package = Join-Path (Get-Location) 'tools\cook'
$results = [Collections.Generic.List[object]]::new()
foreach ($scriptFile in (Get-ChildItem -LiteralPath $package -Filter '*.ps1')) {
    $tokens = $null; $parseErrors = $null
    [void][Management.Automation.Language.Parser]::ParseFile($scriptFile.FullName,[ref]$tokens,[ref]$parseErrors)
    if ($parseErrors.Count) { throw ($parseErrors | Out-String) }
    $results.Add(@{name=('PowerShell syntax: ' + $scriptFile.Name);passed=$true})
}
$global:CookTestCapturedCalls = [Collections.Generic.List[object]]::new()
function global:wsl.exe {
    $received = @($args)
    $global:LASTEXITCODE = 0
    if ('--list' -in $received) { return "Ubuntu-24.04`r" }
    $global:CookTestCapturedCalls.Add($received)
}
$originalDistro = $env:COOK_WSL_DISTRO
$env:COOK_WSL_DISTRO = 'Ubuntu-24.04'
$originalLocation = Get-Location
try {
    $testDirectory = Join-Path (Get-Location) "work\Cook path O'Brien 雪"
    New-Item -ItemType Directory -Path $testDirectory -Force | Out-Null
    Set-Location -LiteralPath $testDirectory
    & (Join-Path $package 'cook.ps1') --current-thread --headless --name literal-test
    $call = @($global:CookTestCapturedCalls[0])
    if ($call[3] -ne $testDirectory) { throw 'Workspace path changed at PowerShell boundary.' }
    $expectedTail = @('cook','--current-thread','--headless','--name','literal-test')
    if (($call[-5..-1] | ConvertTo-Json -Compress) -cne ($expectedTail | ConvertTo-Json -Compress)) { throw 'Cook arguments changed.' }
    $results.Add(@{name='Windows workspace with spaces, apostrophe, Unicode';passed=$true})
    $results.Add(@{name='Current-thread flags preserved without starting Codex';passed=$true})
    $message = @'
Unicode 雪; apostrophe ' and quote " and JSON {"x":"a&b"}
Literal $HOME %PATH% ! ` & | ; $(do-not-execute)
'@
    & (Join-Path $package 'cook-tmux.ps1') send-keys -t '%42' -l -- $message
    $transport = @($global:CookTestCapturedCalls[1])
    if ($transport[-1] -cne $message) { throw 'Multiline literal text changed.' }
    if ($transport[2] -ne '--exec' -or $transport[3] -ne 'tmux') { throw 'Unexpected transport target.' }
    $results.Add(@{name='Literal multiline transport with shell metacharacters';passed=$true})
    & (Join-Path $package 'cook-tmux.ps1') send-keys -t '%42' Enter
    if ($global:CookTestCapturedCalls[2][-1] -ne 'Enter') { throw 'Submission was not separate.' }
    $results.Add(@{name='Enter submission separate from literal input';passed=$true})
} finally {
    Set-Location $originalLocation
    $env:COOK_WSL_DISTRO = $originalDistro
    Remove-Item -LiteralPath Function:\wsl.exe
    Remove-Variable -Name CookTestCapturedCalls -Scope Global
}
@{testedAt=(Get-Date).ToString('o');environment='PowerShell 7 with mocked wsl.exe; no Linux processes';results=$results;liveTransport='Not covered by this mocked suite; use the live transport check.'} |
    ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $originalLocation 'work\validation-powershell.json') -Encoding utf8NoBOM
Write-Output ($results.Count.ToString() + ' PowerShell checks passed. This mocked suite does not test live WSL argument delivery.')
