param([string]$Runner)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\..\src\UpdateInstaller.ps1"
Add-Type -AssemblyName System.IO.Compression.FileSystem

function Assert-Update($Condition, $Description) {
    if (!$Condition) { throw $Description }
}

function Get-FixtureHash($Path) {
    $sha = [Security.Cryptography.SHA256]::Create()
    try { return [BitConverter]::ToString($sha.ComputeHash([IO.File]::ReadAllBytes($Path))).Replace('-', '') }
    finally { $sha.Dispose() }
}

$signed = @{Status='Valid'; SignerCertificate=@{Thumbprint='fixture'}}
Confirm-ToolkitPublisher $signed $signed
foreach ($other in @(@{Status='NotSigned'}, @{Status='HashMismatch'}, @{Status='Valid'; SignerCertificate=@{Thumbprint='other'}})) {
    $accepted = $true
    try { Confirm-ToolkitPublisher $signed $other } catch { $accepted = $false }
    Assert-Update (!$accepted) 'Untrusted publisher accepted'
}

# The production request reader runs against a loopback-only server. A cancellation
# must complete while the server is still holding the rest of the response.
function Test-UpdateStream($Scenario) {
    $server = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, 0)
    $server.Start()
    $client = $null
    try {
        $process = Start-Process -FilePath $Runner -WindowStyle Hidden -WorkingDirectory $fixture -PassThru -ArgumentList @(
            '--stream', $server.LocalEndpoint.Port, $Scenario)
        $accept = $server.AcceptTcpClientAsync()
        Assert-Update ($accept.Wait(5000)) 'Update request timed out'
        $client = $accept.Result
        $stream = $client.GetStream()
        $stream.ReadTimeout = 5000
        [void]$stream.Read([byte[]]::new(4096), 0, 4096)
        $size = if ($Scenario -eq 'known') { 65536 } else { 131072 }
        $length = if ($Scenario -ne 'unknown') { "Content-Length: $size`r`n" } else { '' }
        $headers = [Text.Encoding]::ASCII.GetBytes("HTTP/1.1 200 OK`r`n${length}Connection: close`r`n`r`n")
        $stream.Write($headers, 0, $headers.Length)
        $stream.Write([byte[]]::new(65536), 0, 65536)
        if ($Scenario -ne 'cancel') { $client.Close() }
        Assert-Update ($process.WaitForExit(5000)) "Download stalled in $Scenario"
        Assert-Update ($process.ExitCode -eq 0) "Stream test failed in $Scenario ($($process.ExitCode))"
    } finally {
        if ($client) { $client.Close() }
        $server.Stop()
    }
}

$base = [IO.Path]::GetDirectoryName([IO.Path]::GetFullPath($Runner))
$fixture = [IO.Path]::Combine($base, "Rex's update " + [guid]::NewGuid().ToString('N'))
$target = "$fixture\app"
$payload = "$fixture\payload"
$zip = "$fixture\fixture.zip"
try {
    foreach ($dir in $target, $payload) {
        [void][IO.Directory]::CreateDirectory("$dir\tools")
        foreach ($name in 'ffmpeg','ffprobe','yt-dlp','qjs') {
            [IO.File]::WriteAllText("$dir\tools\$name.exe", $dir)
        }
    }
    # Use a structurally valid PE so the production Authenticode check runs.
    [IO.File]::Copy($Runner, "$target\RexToolkit.exe")
    [IO.File]::AppendAllText("$target\RexToolkit.exe", 'old')
    $oldHash = Get-FixtureHash "$target\RexToolkit.exe"
    [IO.File]::WriteAllText("$target\personal.txt", 'personal')
    [IO.File]::WriteAllText("$payload\tools\added.txt", 'new')
    [IO.File]::Copy($Runner, "$payload\RexToolkit.exe")
    foreach ($scenario in 'known','unknown','short','cancel') { Test-UpdateStream $scenario }
    [IO.Compression.ZipFile]::CreateFromDirectory($payload, $zip, [IO.Compression.CompressionLevel]::Optimal, $true)
    $hash = Get-FixtureHash $zip
    & $Runner $zip ('0' * 64) "$target\RexToolkit.exe" reject
    Assert-Update ($LASTEXITCODE -eq 0) "Checksum preflight failed ($LASTEXITCODE)"
    Assert-Update ((Get-FixtureHash "$target\RexToolkit.exe") -eq $oldHash) 'Modified app before verification'

    $bad = "$fixture\bad.zip"
    $archive = [IO.Compression.ZipFile]::Open($bad, 'Create')
    try {
        [void]$archive.CreateEntry('RexToolkit.exe')
        [void]$archive.CreateEntry('tools/../../outside.txt')
    } finally { $archive.Dispose() }
    $rejected = $false
    try { Expand-VerifiedRelease $bad (Get-FixtureHash $bad) "$fixture\bad" }
    catch { $rejected = $_.Exception.Message -like 'Unexpected package path*' }
    Assert-Update ($rejected -and ![IO.File]::Exists("$fixture\outside.txt")) 'Unsafe path accepted'

    foreach ($case in 'locked','startup') {
        $work = "$fixture\$case"
        Expand-VerifiedRelease $zip $hash "$work\stage"
        $plan = @(New-UpdatePlan "$work\stage" $target "$work\backup")
        Assert-Update ($plan[-1].Target -eq "$target\RexToolkit.exe") 'Main executable must be replaced last'
        $lock = $null
        if ($case -eq 'locked') { $lock = [IO.File]::OpenRead("$target\tools\yt-dlp.exe") }
        $failed = $false
        try { Install-ReleaseFiles $plan }
        catch { $failed = $true }
        finally { if ($lock) { $lock.Dispose() } }
        Assert-Update ($failed -eq ($case -eq 'locked')) "Unexpected file replacement outcome for $case"
        Assert-Update ([IO.File]::Exists("$target\tools\added.txt")) 'Partial install not exercised'
        if ($case -eq 'startup') {
            # A version mismatch makes the fixture executable exit without confirming startup.
            $event = [Threading.ManualResetEvent]::new($false)
            $child = Start-Toolkit "$target\RexToolkit.exe" '--updated 0.11.0 mismatch'
            $rejected = $false
            try { Wait-ToolkitStartup $child $event }
            catch { $rejected = $_.Exception.Message -like '*exited before opening*' }
            finally { $event.Dispose() }
            Assert-Update $rejected 'Failed launch was treated as a successful update'
        }
        Restore-ReleaseFiles $plan
        Assert-Update (![IO.File]::Exists("$target\tools\added.txt")) 'Introduced file not removed'
        Assert-Update ((Get-FixtureHash "$target\RexToolkit.exe") -eq $oldHash) 'Executable not restored'
        Assert-Update ([IO.File]::ReadAllText("$target\tools\ffmpeg.exe") -eq $target) 'Tool not restored'
    }

    & $Runner $zip $hash "$target\RexToolkit.exe" cancel
    Assert-Update ($LASTEXITCODE -eq 0) 'Cancelled installer could commit'
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ([IO.Directory]::GetDirectories($target, '.rex-update-*').Length) {
        if ($timer.Elapsed.TotalSeconds -gt 5) { throw 'Cancelled update left a backup folder' }
        Start-Sleep -Milliseconds 100
    }
    Assert-Update ((Get-FixtureHash "$target\RexToolkit.exe") -eq $oldHash) 'Cancelled update installed'
    & $Runner $zip $hash "$target\RexToolkit.exe" commit
    Assert-Update ($LASTEXITCODE -eq 0) "Installer handoff failed ($LASTEXITCODE)"
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while (![IO.File]::Exists("$target\booted.txt") -or [IO.Directory]::GetDirectories($target, '.rex-update-*').Length) {
        if ($timer.Elapsed.TotalSeconds -gt 15) { throw 'Updated process did not acknowledge startup' }
        Start-Sleep -Milliseconds 100
    }
    Assert-Update ([IO.File]::ReadAllText("$target\personal.txt") -eq 'personal') 'Unrelated file modified'
    Assert-Update ([IO.File]::ReadAllText("$target\tools\ffmpeg.exe") -eq $payload) 'Tool not installed'
    Write-Output 'Verified manifest, checksum rejection, extraction, partial rollback, startup rollback and handoff.'
} finally {
    if ([IO.Path]::GetDirectoryName($fixture) -eq $base -and [IO.Directory]::Exists($fixture)) {
        Remove-Item -LiteralPath $fixture -Recurse -Force
    }
}
