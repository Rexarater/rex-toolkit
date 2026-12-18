# Embedded in RexToolkit.exe. Keep paths as literal arguments, never script text.
param([int]$ParentId, [string]$AppExe, [string]$Version, [string]$Digest, [string]$Token)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression

function Expand-VerifiedRelease($ZipPath, $Hash, $Stage, $StopEvent) {
    # Keep the same read-only file handle from hashing through extraction.
    $stream = [IO.File]::OpenRead($ZipPath)
    $sha = [Security.Cryptography.SHA256]::Create()
    try {
        $actual = [BitConverter]::ToString($sha.ComputeHash($stream)).Replace('-', '')
        if ($actual -ne $Hash) { throw 'The download failed its SHA-256 check. Please retry the download.' }
        $stream.Position = 0
        $archive = [IO.Compression.ZipArchive]::new($stream, [IO.Compression.ZipArchiveMode]::Read)
        try {
            if ($archive.Entries.Count -gt 10000) { throw 'Too many files in this release.' }
            $entries = @($archive.Entries | Where-Object { $_.Name -eq 'RexToolkit.exe' })
            if ($entries.Count -ne 1) { throw 'The package must contain exactly one RexToolkit.exe.' }
            $root = $entries[0].FullName -replace 'RexToolkit\.exe$', ''
            $total = 0L
            foreach ($entry in $archive.Entries) {
                if ($StopEvent -and $StopEvent.WaitOne(0)) { throw 'Update cancelled.' }
                if (!$entry.Name) { continue }
                if (!$entry.FullName.StartsWith($root, [StringComparison]::Ordinal)) {
                    throw 'Unexpected file outside the release folder.'
                }
                $name = $entry.FullName.Substring($root.Length).Replace('/', '\')
                if ($name -notmatch '^(RexToolkit\.exe|THIRD_PARTY_LICENSES\.md|(tools|assets|docs)\\.+)$' -or
                    $name -match '[:*?"<>|\x00-\x1f]' -or $name -match '(^|\\)(\\|[^\\]*[. ](\\|$))' -or
                    $name -match '(^|\\)(CON|PRN|AUX|NUL|LPT[0-9]|COM[0-9])(\.|\\|$)') {
                    throw "Unexpected package path: $name"
                }
                $total += $entry.Length
                if ($total -gt 2GB) { throw 'The unpacked update exceeds the size limit.' }
                $path = [IO.Path]::Combine($Stage, $name)
                [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($path))
                $file = [IO.File]::Open($path, [IO.FileMode]::CreateNew)
                try {
                    $inputStream = $entry.Open()
                    try { $inputStream.CopyTo($file) } finally { $inputStream.Dispose() }
                    if ($file.Length -ne $entry.Length) { throw "Incomplete file: $name" }
                } finally { $file.Dispose() }
            }
        } finally { $archive.Dispose() }
    } finally { $sha.Dispose(); $stream.Dispose() }

    foreach ($name in 'RexToolkit.exe','tools\ffmpeg.exe','tools\ffprobe.exe','tools\yt-dlp.exe','tools\qjs.exe') {
        if ([IO.FileInfo]::new([IO.Path]::Combine($Stage, $name)).Length -le 0) {
            throw "Missing or empty release file: $name"
        }
    }
}

function Confirm-ToolkitPublisher($Current, $Next) {
    if ($Current.Status -eq 'NotSigned' -and $Next.Status -eq 'NotSigned') { return }
    if ($Current.Status -ne 'Valid' -or $Next.Status -ne 'Valid' -or
        !$Current.SignerCertificate -or !$Next.SignerCertificate -or
        $Current.SignerCertificate.Thumbprint -ne $Next.SignerCertificate.Thumbprint) {
        throw 'The application publisher could not be verified against this installation. Review the release manually.'
    }
}

function New-UpdatePlan($Stage, $AppDir, $Backup, $StopEvent) {
    # The backup is complete before the running app is asked to exit.
    $files = [IO.Directory]::GetFiles($Stage, '*', [IO.SearchOption]::AllDirectories)
    foreach ($source in ($files | Sort-Object { [int]($_ -eq "$Stage\RexToolkit.exe") }, { $_ })) {
        $name = $source.Substring($Stage.Length + 1)
        if ($StopEvent -and $StopEvent.WaitOne(0)) { throw 'Update cancelled.' }
        $target = [IO.Path]::Combine($AppDir, $name)
        $saved = [IO.Path]::Combine($Backup, $name)
        $part = $AppDir
        foreach ($segment in $name.Split('\')) {
            $part = [IO.Path]::Combine($part, $segment)
            if ((Test-Path -LiteralPath $part) -and
                ([IO.File]::GetAttributes($part) -band [IO.FileAttributes]::ReparsePoint)) {
                throw "Cannot replace a linked path: $name"
            }
        }
        if ([IO.Directory]::Exists($target)) { throw "A folder blocks the update: $name" }
        $existing = [IO.File]::Exists($target)
        if ($existing) {
            [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($saved))
            [IO.File]::Copy($target, $saved)
        }
        [pscustomobject]@{ Source=$source; Target=$target; Saved=$saved; Existing=$existing; Changed=$false }
    }
}

function Install-ReleaseFiles($Plan) {
    foreach ($item in $Plan) {
        [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($item.Target))
        if ($item.Existing) {
            # Keep the preflight copy independent of any partial Replace failure.
            try { [IO.File]::Replace($item.Source, $item.Target, ($item.Saved + '.replaced')) }
            finally {
                $item.Changed = ![IO.File]::Exists($item.Source) -or ![IO.File]::Exists($item.Target)
            }
        } else {
            [IO.File]::Move($item.Source, $item.Target)
            $item.Changed = $true
        }
    }
}

function Restore-ReleaseFiles($Plan) {
    $failures = @()
    for ($i = $Plan.Count - 1; $i -ge 0; $i--) {
        $item = $Plan[$i]
        if (!$item.Changed) { continue }
        try {
            if ($item.Existing) {
                $copy = $item.Saved + '.restore'
                [IO.File]::Copy($item.Saved, $copy)
                if ([IO.File]::Exists($item.Target)) {
                    [IO.File]::Replace($copy, $item.Target, ($item.Saved + '.failed'))
                } else { [IO.File]::Move($copy, $item.Target) }
            } else { [IO.File]::Delete($item.Target) }
        } catch { $failures += $item.Target }
    }
    if ($failures.Count) { throw "Could not restore: $($failures -join ', ')" }
}

function Start-Toolkit($Path, $Arguments) {
    $start = [Diagnostics.ProcessStartInfo]::new($Path, $Arguments)
    $start.WorkingDirectory = [IO.Path]::GetDirectoryName($Path)
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    return [Diagnostics.Process]::Start($start)
}

function Wait-ToolkitStartup($Process, $StartedEvent) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while (!$StartedEvent.WaitOne(200)) {
        if ($Process.HasExited -and !$StartedEvent.WaitOne(0)) {
            throw 'The updated toolkit exited before opening its main window.'
        }
        if ($timer.Elapsed.TotalSeconds -ge 90) {
            throw 'The updated toolkit did not confirm startup.'
        }
    }
}

function Invoke-ToolkitUpdate {
    $appDir = [IO.Path]::GetDirectoryName($AppExe)
    $work = [IO.Path]::Combine($appDir, ".rex-update-$Token")
    $stage = "$work\new"
    $backup = "$work\backup"
    $owned = $false
    $handoff = $false
    $keep = $false
    $closed = $false
    $child = $null
    try {
        Add-Type -AssemblyName System.Windows.Forms
        $parent = [Diagnostics.Process]::GetProcessById($ParentId)
        $stop = [Threading.EventWaitHandle]::OpenExisting("Local\RexUpdateStop-$Token")
        $started = [Threading.EventWaitHandle]::new($false, [Threading.EventResetMode]::ManualReset, "Local\RexUpdateStarted-$Token")
        if (Test-Path -LiteralPath $work) { throw 'The update workspace already exists.' }
        [void][IO.Directory]::CreateDirectory($work)
        $owned = $true
        # Preflight cannot have modified the installation. Revoke permission to
        # prune backups before the first replacement, even across a power loss.
        [IO.File]::WriteAllText("$work\cleanup-ok", $Token)
        Expand-VerifiedRelease "$PSScriptRoot\release.zip" $Digest $stage $stop
        Import-Module "$PSHOME\Modules\Microsoft.PowerShell.Security\Microsoft.PowerShell.Security.psd1" -ErrorAction Stop
        Confirm-ToolkitPublisher (Get-AuthenticodeSignature -LiteralPath $AppExe) (Get-AuthenticodeSignature -LiteralPath "$stage\RexToolkit.exe")
        $plan = @(New-UpdatePlan $stage $appDir $backup $stop)
        if ($parent.HasExited) { throw 'The toolkit closed before setup was ready.' }
        $commit = [Threading.EventWaitHandle]::OpenExisting("Local\RexUpdateCommit-$Token")
        $ready = [Threading.EventWaitHandle]::OpenExisting("Local\RexUpdateReady-$Token")
        [void]$ready.Set()
        while (!$commit.WaitOne(500)) {
            if ($stop.WaitOne(0)) { return }
            if ($parent.HasExited -and !$commit.WaitOne(0)) { return }
        }
        $handoff = $true
        if (!$parent.WaitForExit(120000)) { throw "Rex's Toolkit did not close in time. No files were replaced." }
        $closed = $true
        [IO.File]::WriteAllText("$work\pending", $Version)
        [IO.File]::Delete("$work\cleanup-ok")
        Install-ReleaseFiles $plan
        $child = Start-Toolkit $AppExe "--updated $Version $Token"
        Wait-ToolkitStartup $child $started
    } catch {
        $reason = $_.Exception.Message
        if (!$handoff) {
            if ($stop -and $stop.WaitOne(0)) { return }
            [IO.File]::WriteAllText("$PSScriptRoot\error.txt", $reason, [Text.Encoding]::Unicode)
            throw
        }
        if ($closed) {
            try {
                if ($child -and !$child.HasExited) { throw 'The new process is still running. Close it before recovery.' }
                Restore-ReleaseFiles $plan
                $reason += "`nThe previous version was restored."
                [IO.File]::Delete("$work\pending")
                [void](Start-Toolkit $AppExe '')
            } catch {
                $keep = $true
                $reason += "`n$($_.Exception.Message)`nRecovery files: $backup"
            }
        }
        [void][Windows.Forms.MessageBox]::Show($reason, "Rex's Toolkit update failed", 'OK', 'Error')
    } finally {
        if ($owned -and !$keep) {
            try { [IO.File]::Delete("$work\pending") } catch {}
            try { [IO.Directory]::Delete($work, $true) }
            catch {
                # A locked file can outlive setup. Startup maintenance can retry.
                try { [IO.File]::WriteAllText("$work\cleanup-ok", $Token) } catch {}
            }
        }
    }
}

if ($MyInvocation.InvocationName -ne '.') { Invoke-ToolkitUpdate }
