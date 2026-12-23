<#
.SYNOPSIS
  The checks a CI would run, for a repository that cannot have one.

.DESCRIPTION
  Every behaviour test needs the game, so this covers what can be checked here: skill copies,
  versions (once CHANGELOG.md and src/version.h exist), the fixes index, and what must not be in
  tracked files. Grow it as the project grows: a rule a script can check belongs here.

  Exits 1 if anything fails.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File tools\check-repo.ps1
#>

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location -LiteralPath $root
$failures = 0

function Report([string]$name, [string[]]$problems) {
    if ($problems.Count -eq 0) {
        Write-Output "ok    $name"
        return
    }
    $script:failures++
    Write-Output "FAIL  $name"
    $problems | ForEach-Object { Write-Output "      $_" }
}

# Skill copies
$sync = @(& powershell -NoProfile -ExecutionPolicy Bypass -File tools\sync-agent-skills.ps1 -Check)
Report 'skills in sync' $(if ($LASTEXITCODE -ne 0) { $sync } else { @() })

# Versions
if ((Test-Path CHANGELOG.md) -and (Test-Path src\version.h)) {
    $match = Select-String -Path CHANGELOG.md -Pattern '^## (\d+\.\d+\.\d+)' | Select-Object -First 1
    $versionProblems = @()
    if (-not $match) {
        $versionProblems += 'CHANGELOG.md has no ## x.y.z heading'
    }
    else {
        $changelog = $match.Matches[0].Groups[1].Value
        $header = Get-Content src\version.h -Raw
        if ($header -notmatch "#define ENGINEFIX_VERSION\s+`"$([regex]::Escape($changelog))`"") {
            $versionProblems += "ENGINEFIX_VERSION differs from CHANGELOG.md ($changelog)"
        }
        if ($header -notmatch "#define ENGINEFIX_VERSION_BIN\s+$($changelog -replace '\.', ','),0") {
            $versionProblems += "ENGINEFIX_VERSION_BIN differs from CHANGELOG.md ($changelog)"
        }
    }
    Report 'versions match' $versionProblems
}
else {
    Write-Output 'skip  versions (no CHANGELOG.md or src/version.h yet)'
}

# Fixes index
$fixes = @(Get-ChildItem docs\fixes -Filter *.md -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -ne 'README.md' })
if ($fixes.Count -gt 0) {
    $index = if (Test-Path docs\fixes\README.md) { Get-Content docs\fixes\README.md -Raw } else { '' }
    $unlisted = @($fixes |
        Where-Object { $index -notmatch [regex]::Escape("($($_.Name))") } |
        ForEach-Object { "$($_.Name) is not in docs/fixes/README.md" })
    Report 'fixes index' $unlisted
}
else {
    Write-Output 'skip  fixes index (no fix entries yet)'
}

# Tracked files: build output, game files and personal notes stay out.
$tracked = @(& git ls-files)
$forbidden = @($tracked | Where-Object {
    $_ -match '^docs/(plans|local)/' -or
    $_ -match '^tools/(game-files|ghidra-inputs)/' -or
    $_ -match '\.(exe|dll|asi|pdb|upk|xxx|tfc|sav|dmp)$'
} | ForEach-Object { "$_ should not be tracked" })
Report 'nothing forbidden tracked' $forbidden

# Machine paths, Steam IDs and pointers to personal notes. AGENTS.md and the conventions
# describe these folders, the skills and agents use them, and this script names the patterns.
$allowed = '^(AGENTS\.md|docs/conventions\.md|\.gitignore|\.agents/|\.claude/|tools/check-repo\.ps1)'
$patterns = @(
    'C:[\\/]Users[\\/]',
    'SteamLibrary',
    'userdata[\\/][0-9]{7,}',
    '7656119[0-9]{10}',
    'docs/plans/',
    'docs/local/'
)
$leaks = @()
foreach ($pattern in $patterns) {
    $hits = @(& git grep -n -I -E -e $pattern 2>$null)
    $leaks += @($hits | Where-Object { ($_ -split ':')[0] -notmatch $allowed })
}
Report 'no machine paths or note pointers' @($leaks | ForEach-Object { $_.Substring(0, [Math]::Min(110, $_.Length)) })

if ($failures -gt 0) {
    Write-Output "$failures check(s) failed"
    exit 1
}
Write-Output 'all checks passed'
exit 0
