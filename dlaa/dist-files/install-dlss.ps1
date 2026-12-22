param(
  # For tests: another place to take the file from, and no question.
  [string]$Source = "https://raw.githubusercontent.com/NVIDIA/DLSS/9981c6350dc58c0ce21f024fd65e31e851c31689/lib/Windows_x86_64/rel/nvngx_dlss.dll",
  [switch]$Yes
)

# Downloads NVIDIA's nvngx_dlss.dll (DLSS 310.9.16) from NVIDIA's own GitHub page into the folder of
# this script, which is the "dlaa" folder next to the mod. Nothing else on the computer is changed.
# The file is only kept when it is exactly the version the mod was tested with, signed by NVIDIA.

$ErrorActionPreference = "Stop"
$sha256 = "d00b5b0ab29c3ca101b70c3a5ecb3a01b7ef33766a3383a28a18623083e6123e"
$target = Join-Path $PSScriptRoot "nvngx_dlss.dll"
$part = "$target.part"

function Test-Dll([string]$path) {
  if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { return $false }
  if ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $sha256) { return $false }
  $signature = Get-AuthenticodeSignature -LiteralPath $path
  return $signature.Status -eq "Valid" -and $signature.SignerCertificate.Subject -like "*O=NVIDIA Corporation*"
}

try {
  if (-not (Test-Path -LiteralPath (Join-Path $PSScriptRoot "dsf-dlss5-helper.exe"))) {
    throw "Run this from the mod's 'dlaa' folder, where dsf-dlss5-helper.exe is."
  }
  if (Test-Dll $target) { Write-Host "nvngx_dlss.dll is already here. Nothing to do."; exit 0 }
  Write-Host "DLSS in this mod needs a file from NVIDIA: nvngx_dlss.dll, 56 MB, and an RTX card."
  Write-Host "From:    $Source"
  Write-Host "To:      $target"
  Write-Host "Licence: https://github.com/NVIDIA/DLSS/blob/main/LICENSE.txt"
  if (Test-Path -LiteralPath $target) { Write-Host "Another version is there now. It will be kept as nvngx_dlss.dll.old." }
  if (-not $Yes -and (Read-Host "Download it and accept NVIDIA's licence? (y/n)") -notmatch "^[yY]") { Write-Host "Nothing was downloaded."; exit 0 }
  Write-Host "Downloading..."
  [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
  (New-Object Net.WebClient).DownloadFile($Source, $part)
  if (-not (Test-Dll $part)) { throw "The file is not the one that was expected, so it was not installed. Please try again." }
  if (Test-Path -LiteralPath $target) { Move-Item -LiteralPath $target -Destination "$target.old" -Force }
  Move-Item -LiteralPath $part -Destination $target
  Write-Host "Done. Start the game, press + on the number pad and switch DLSS on."
  exit 0
} catch {
  if (Test-Path -LiteralPath $part) { Remove-Item -LiteralPath $part -Force }
  Write-Host "Not installed: $($_.Exception.Message)" -ForegroundColor Red
  exit 1
}
