# Which of build.cmd's native targets need building: those whose output is missing or older than any of its inputs
# (files, or folders: every file under them). build.cmd asks once for all of them and builds only those listed.
#   stale.ps1 -List <file> [-All] "<name>|<output>|<input>|<input>..." ...
# Writes the names of the stale targets to <file>, one a line (all of them with -All).
param(
    [Parameter(Mandatory = $true)][string]$List,
    [switch]$All,
    [Parameter(ValueFromRemainingArguments = $true)][string[]]$Targets
)
$ErrorActionPreference = 'Stop'
$newest = @{}  # input path -> its newest write time (folders walked once even when several targets share them)
function Newest([string]$path) {
    if ($newest.ContainsKey($path)) { return $newest[$path] }
    $time = [datetime]::MinValue
    if (Test-Path -LiteralPath $path -PathType Container) {
        foreach ($f in Get-ChildItem -LiteralPath $path -Recurse -File -ErrorAction SilentlyContinue) {
            if ($f.LastWriteTimeUtc -gt $time) { $time = $f.LastWriteTimeUtc }
        }
    } elseif (Test-Path -LiteralPath $path -PathType Leaf) {
        $time = (Get-Item -LiteralPath $path).LastWriteTimeUtc
    } else {
        $time = [datetime]::MaxValue  # an input that isn't there (a library not built yet): build
    }
    $newest[$path] = $time
    return $time
}
$stale = New-Object System.Collections.Generic.List[string]
foreach ($t in $Targets) {
    $parts = $t.Split('|')
    if ($parts.Count -lt 2) { continue }
    $name = $parts[0]; $output = $parts[1]
    if ($All -or -not (Test-Path -LiteralPath $output -PathType Leaf)) { $stale.Add($name); continue }
    $built = (Get-Item -LiteralPath $output).LastWriteTimeUtc
    for ($i = 2; $i -lt $parts.Count; $i++) {
        $in = $parts[$i]
        if ($in -and (Newest $in) -gt $built) { $stale.Add($name); break }
    }
}
if ($stale.Count -eq 0) { Set-Content -LiteralPath $List -Value '' -Encoding ascii }
else { Set-Content -LiteralPath $List -Value $stale -Encoding ascii }
