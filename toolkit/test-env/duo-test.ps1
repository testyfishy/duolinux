#requires -version 5
<#
  duo-test.ps1 - Privacy-safe test and audit wrapper for the Duo Lite.

  Host resolution order (no personal IPs/hostnames stored in git):
    1. -HostName parameter
    2. $env:DUO_HOST
    3. out\device.json ("test_host" or "ssh_host" field, gitignored)
    4. USB gadget default: 10.55.0.1

  Usage:
    powershell -ExecutionPolicy Bypass -File .\toolkit\test-env\duo-test.ps1 -Action check
    powershell -ExecutionPolicy Bypass -File .\toolkit\test-env\duo-test.ps1 -Action audit
    powershell -ExecutionPolicy Bypass -File .\toolkit\test-env\duo-test.ps1 -Action sh -Cmd "uname -a"
    powershell -ExecutionPolicy Bypass -File .\toolkit\test-env\duo-test.ps1 -Action scp-to -Src .\file -Dst /tmp/file
    powershell -ExecutionPolicy Bypass -File .\toolkit\test-env\duo-test.ps1 -Action scp-from -Src /tmp/file -Dst .\out\test-logs\file
#>
param(
  [ValidateSet("check", "audit", "sh", "scp-to", "scp-from")]
  [string]$Action = "check",
  [string]$HostName = "",
  [string]$User = "root",
  [string]$KeyPath = "",
  [string]$Cmd = "",
  [string]$Src = "",
  [string]$Dst = ""
)

$ErrorActionPreference = "Stop"
$Repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$Ssh = "C:\Windows\System32\OpenSSH\ssh.exe"
$Scp = "C:\Windows\System32\OpenSSH\scp.exe"
if (-not (Test-Path $Ssh)) { $Ssh = "ssh" }
if (-not (Test-Path $Scp)) { $Scp = "scp" }

function Resolve-SafeKeyPath {
  $src = $KeyPath
  if (-not $src) {
    $userKey = Join-Path $env:USERPROFILE ".ssh\duo_key"
    $repoKey = Join-Path $Repo "out\duo_ssh_key"
    if (Test-Path $userKey) { $src = $userKey }
    elseif (Test-Path $repoKey) { $src = $repoKey }
    else { throw "SSH key not found at $userKey or $repoKey. Pass -KeyPath." }
  } elseif (-not (Test-Path $src)) {
    throw "SSH key not found at $src."
  }

  $stageDir = Join-Path $env:LOCALAPPDATA "duolinux"
  $staged = Join-Path $stageDir "duo_ssh_key"
  $needsStage = $src.StartsWith($Repo, [System.StringComparison]::OrdinalIgnoreCase)
  if (-not $needsStage) {
    $aclOut = icacls $src 2>&1 | Out-String
    if ($aclOut -match 'Authenticated Users|Everyone|BUILTIN\\Users') { $needsStage = $true }
  }
  if (-not $needsStage) { return $src }

  New-Item -ItemType Directory -Force -Path $stageDir | Out-Null
  if (Test-Path $staged) {
    & icacls $staged /grant:r "${env:USERNAME}:(F)" > $null 2>&1
    Remove-Item $staged -Force -ErrorAction SilentlyContinue
  }
  Copy-Item -Path $src -Destination $staged -Force
  & icacls $staged /inheritance:r /grant:r "${env:USERNAME}:(R)" > $null 2>&1
  if ($LASTEXITCODE -ne 0) { throw "Failed to lock down ACL on staged SSH key $staged" }
  return $staged
}

function Resolve-TargetHost {
  if ($HostName) { return $HostName }
  if ($env:DUO_HOST) { return $env:DUO_HOST }
  $devJson = Join-Path $Repo "out\device.json"
  if (Test-Path $devJson) {
    try {
      $cfg = Get-Content $devJson -Raw | ConvertFrom-Json
      if ($cfg.test_host) { return [string]$cfg.test_host }
      if ($cfg.ssh_host) { return [string]$cfg.ssh_host }
    } catch { }
  }
  return "10.55.0.1"
}

function Get-UsbAdapter {
  Get-NetAdapter -ErrorAction SilentlyContinue |
    Where-Object { $_.InterfaceDescription -match 'UsbNcm|NCM|RNDIS|USB' -and $_.InterfaceDescription -notmatch 'Realtek USB GbE' } |
    Select-Object -First 1
}

$script:ResolvedKey = $null
function Get-SshOpts {
  if (-not $script:ResolvedKey) { $script:ResolvedKey = Resolve-SafeKeyPath }
  return @("-i", $script:ResolvedKey, "-o", "BatchMode=yes", "-o", "StrictHostKeyChecking=no", "-o", "UserKnownHostsFile=NUL", "-o", "ConnectTimeout=8")
}

function Invoke-Ssh([string]$TargetHost, [string]$TargetUser, [string]$RemoteCmd) {
  $opts = Get-SshOpts
  $prev = $ErrorActionPreference
  $ErrorActionPreference = "Continue"
  try {
    & $Ssh @opts "$TargetUser@$TargetHost" $RemoteCmd 2>&1
  } finally {
    $ErrorActionPreference = $prev
  }
}

function Invoke-Scp([string]$From, [string]$To) {
  $opts = Get-SshOpts
  $prev = $ErrorActionPreference
  $ErrorActionPreference = "Continue"
  try {
    & $Scp @opts $From $To 2>&1
  } finally {
    $ErrorActionPreference = $prev
  }
}

$Target = Resolve-TargetHost

switch ($Action) {
  "check" {
    Write-Host "=== USB Gadget Adapter ==="
    $ad = Get-UsbAdapter
    if (-not $ad) {
      Write-Host "  adapter: none detected"
    } else {
      Write-Host "  adapter: $($ad.Name) ($($ad.InterfaceDescription)) [$($ad.Status)] ifIndex=$($ad.ifIndex)"
      $ips = Get-NetIPAddress -InterfaceIndex $ad.ifIndex -ErrorAction SilentlyContinue |
               Select-Object AddressFamily, IPAddress, PrefixLength
      foreach ($ip in $ips) {
        Write-Host "  host-ip: [$($ip.AddressFamily)] $($ip.IPAddress)/$($ip.PrefixLength)"
      }
      $has10 = $ips | Where-Object { $_.IPAddress -eq "10.55.0.2" }
      if (-not $has10) {
        Write-Host "  NOTE: 10.55.0.2/24 is not assigned on $($ad.Name). Run in an Administrator PowerShell:"
        Write-Host "    .\out\remote\set-duo-link.ps1"
      }
      $v6nbr = Get-NetNeighbor -InterfaceIndex $ad.ifIndex -AddressFamily IPv6 -ErrorAction SilentlyContinue |
                 Where-Object { $_.IPAddress -like "fe80::*" -and $_.State -eq "Reachable" }
      foreach ($n in $v6nbr) {
        Write-Host "  usb-v6-neighbor: $($n.IPAddress)%$($ad.ifIndex) ($($n.LinkLayerAddress))"
      }
    }

    Write-Host "`n=== SSH Check ($User@$Target) ==="
    $probeCmd = 'echo "kernel: $(uname -r)"; echo "root: $(findmnt -no SOURCE /)"; echo "uptime: $(uptime -p)"'
    $out = Invoke-Ssh $Target $User $probeCmd 2>&1
    if ($LASTEXITCODE -eq 0) {
      $out | ForEach-Object { Write-Host "  $_" }
      exit 0
    }
    if ($User -eq "root") {
      Write-Host "  root failed, trying duo@$Target..."
      $out2 = Invoke-Ssh $Target "duo" $probeCmd 2>&1
      if ($LASTEXITCODE -eq 0) {
        $out2 | ForEach-Object { Write-Host "  $_" }
        exit 0
      }
      $out2 | ForEach-Object { Write-Host "  $_" }
    } else {
      $out | ForEach-Object { Write-Host "  $_" }
    }
    exit 1
  }

  "audit" {
    $auditLocal = Join-Path $PSScriptRoot "audit-device.sh"
    if (-not (Test-Path $auditLocal)) { throw "Missing $auditLocal" }
    $logDir = Join-Path $Repo "out\test-logs"
    New-Item -ItemType Directory -Force -Path $logDir | Out-Null
    $stamp = Get-Date -Format "yyyyMMdd-HHmmss"
    $logFile = Join-Path $logDir "audit-$stamp.log"

    $activeUser = $User
    $scpOut = Invoke-Scp $auditLocal "${activeUser}@${Target}:/tmp/duo-audit.sh"
    if ($LASTEXITCODE -ne 0 -and $activeUser -eq "root") {
      $activeUser = "duo"
      $scpOut = Invoke-Scp $auditLocal "${activeUser}@${Target}:/tmp/duo-audit.sh"
    }
    if ($LASTEXITCODE -ne 0) {
      $scpOut | ForEach-Object { Write-Host $_ }
      throw "scp of audit-device.sh failed (rc=$LASTEXITCODE)"
    }

    $runCmd = if ($activeUser -eq "root") {
      "sed -i 's/\r`$//' /tmp/duo-audit.sh && bash /tmp/duo-audit.sh"
    } else {
      "sed -i 's/\r`$//' /tmp/duo-audit.sh && if sudo -n true 2>/dev/null; then sudo bash /tmp/duo-audit.sh; else bash /tmp/duo-audit.sh; fi"
    }
    $result = Invoke-Ssh $Target $activeUser $runCmd
    $rc = $LASTEXITCODE
    $result | Out-File -FilePath $logFile -Encoding utf8
    $result | ForEach-Object { Write-Host $_ }
    Write-Host "`nSaved audit log (gitignored): $logFile"
    exit $rc
  }

  "sh" {
    if (-not $Cmd) { throw "Provide -Cmd '...'" }
    Invoke-Ssh $Target $User $Cmd
    exit $LASTEXITCODE
  }

  "scp-to" {
    if (-not $Src -or -not $Dst) { throw "Provide -Src and -Dst" }
    $opts = Get-SshOpts
    & $Scp @opts $Src "${User}@${Target}:$Dst"
    exit $LASTEXITCODE
  }

  "scp-from" {
    if (-not $Src -or -not $Dst) { throw "Provide -Src and -Dst" }
    $opts = Get-SshOpts
    & $Scp @opts "${User}@${Target}:$Src" $Dst
    exit $LASTEXITCODE
  }
}
