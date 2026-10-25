<#
lab.ps1 — LỆNH DUY NHẤT của sandbox trên Windows (bản Linux: lab.sh, cùng bộ lệnh). Laptop Windows điều khiển máy
ảo Ubuntu sandbox qua SSH (mạng Host-only); mọi việc trong Ubuntu lab.ps1 gửi qua SSH, không cần gọi file nào khác.
Chạy được trên Windows PowerShell 5.1.

  .\lab.ps1                 menu: chọn bằng số, mọi lựa chọn (chip, mạng, realtime) script tự hỏi
  .\lab.ps1 help            đủ lệnh, theo nhóm
  .\lab.ps1 <lệnh>          vd: e2e, push, run, selftest, watch, console

Cấu hình: lab.conf cạnh file này (chép từ lab.conf.example). Thiết kế: emu/sandbox/README.md.
Bị chặn chạy script: powershell -ExecutionPolicy Bypass -File .\lab.ps1 doctor
#>
param(
    [Parameter(Position = 0)][string]$Command = "menu",
    [Parameter(Position = 1)][string]$Arg = "",
    [Parameter(Position = 2, ValueFromRemainingArguments = $true)][string[]]$Rest = @(),
    [switch]$Yes,
    [switch]$NoPcap,
    [switch]$Force,
    [switch]$Inetsim,
    [switch]$Realtime,
    [switch]$Agent,
    [switch]$Benign,
    [switch]$ChipsParallel,
    [switch]$Follow,
    [switch]$Test,
    [switch]$ConfirmHelloRemoved,
    [switch]$InPane              # nội bộ: e2e đang chạy trong pane trái của Windows Terminal (không chia tiếp)
)
# "Continue": với "Stop", PowerShell 5.1 coi mọi dòng stderr của lệnh ngoài (ssh, vmrun) là lỗi và dừng script
$ErrorActionPreference = "Continue"
try { [Console]::OutputEncoding = [System.Text.Encoding]::UTF8 } catch { }

$HostDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$script:Bound = $PSBoundParameters      # Split chạy lại lệnh trong Windows Terminal với đúng các cờ đã gõ
$ConfPath = Join-Path $HostDir "lab.conf"
$ProfilePath = Join-Path $HostDir "setup\ram_profile.conf"
$LogPath = Join-Path $HostDir "lab.log"
$Chips = @("arm", "mips", "mipsel", "x86")
$script:Fails = 0

# Mở file với FileShare.ReadWrite: chương trình khác đang đọc / tail lab.log không làm hỏng lệnh (Add-Content đòi độc
# quyền và báo lỗi đỏ, try/catch không bắt được lỗi non-terminating). Ghi log lỗi thì bỏ qua, không dừng lệnh.
function Log([string]$m) {
    try {
        $fs = [IO.File]::Open($LogPath, [IO.FileMode]::Append, [IO.FileAccess]::Write, [IO.FileShare]::ReadWrite)
        $w = New-Object IO.StreamWriter($fs, (New-Object Text.UTF8Encoding $false))
        $w.WriteLine(("{0} {1}" -f (Get-Date -Format "yyyy-MM-dd HH:mm:ss"), $m)); $w.Dispose()
    } catch { }
}
function Say([string]$m) { Write-Host $m; Log $m }
# $script:Quiet (màn 1 của e2e, e2e chọn "Sửa"): không in mục ĐẠT / tên nhóm, chỉ hiện chỗ hỏng và cách sửa (vẫn ghi lab.log)
$script:Quiet = $false
function Step([string]$m) { if (-not $script:Quiet) { Write-Host ""; Write-Host "==== $m ====" -ForegroundColor White }; Log "==== $m" }
function Ok([string]$m) { if (-not $script:Quiet) { Write-Host "  [ĐẠT] " -ForegroundColor Green -NoNewline; Write-Host $m }; Log "[ĐẠT] $m" }
function Bad([string]$m) { Write-Host "  [HỎNG] " -ForegroundColor Red -NoNewline; Write-Host $m; Log "[HỎNG] $m"; $script:Fails++ }
function Warn([string]$m) { Write-Host "  [LƯU Ý] " -ForegroundColor Yellow -NoNewline; Write-Host $m; Log "[LƯU Ý] $m" }
function Info([string]$m) { Write-Host "  $m" -ForegroundColor DarkGray; Log $m }
# Die: ném lỗi (không exit) để menu / e2e bắt được rồi hỏi thử lại / sửa; ngoài cùng (cuối file) in [LỖI], thoát mã 1
function Die([string]$m) { Log "[LỖI] $m"; throw $m }
function ShowErr($e) { Write-Host ""; Write-Host "[LỖI] $e" -ForegroundColor Red }

function AskYN([string]$q, [string]$def = "n") {
    $hint = if ($def -eq "y") { "[Y/n]" } else { "[y/N]" }
    if ($Yes) { Write-Host "$q $hint y (-Yes)"; return $true }
    while ($true) {
        $a = Read-Host "$q $hint"
        if ([string]::IsNullOrWhiteSpace($a)) { $a = $def }
        switch -Regex ($a.Trim().ToLower()) {
            '^(y|yes|c|co|có)$' { Log "HỎI $q -> y"; return $true }
            '^(n|no|k|khong|không)$' { Log "HỎI $q -> n"; return $false }
        }
    }
}

function IsAdmin {
    $p = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
    return $p.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

# Fix "mô tả" @("lệnh PowerShell", ...) [-Admin]: in đúng lệnh, hỏi, chạy (cần admin thì mở 1 cửa sổ quyền admin chạy các lệnh đó)
function Fix([string]$desc, [string[]]$cmds, [switch]$Admin) {
    Write-Host "    Cách sửa: $desc" -ForegroundColor White
    foreach ($c in $cmds) { Write-Host "      PS> $c" -ForegroundColor DarkGray }
    if ($Admin -and -not (IsAdmin)) { Write-Host "      (cần quyền Administrator: Windows sẽ hỏi UAC)" -ForegroundColor DarkGray }
    if (-not (AskYN "    Chạy các lệnh trên?" "n")) { Info "    bỏ qua"; return $false }
    foreach ($c in $cmds) { Log "PS> $c" }
    if ($Admin -and -not (IsAdmin)) {
        # cửa sổ admin chạy từng lệnh, DỪNG ở lệnh lỗi đầu tiên (vd sao lưu hỏng thì không đổi gì), ghi lỗi / mã thoát ra
        # file để cửa sổ này đọc lại (mã thoát của cửa sổ admin không nói gì)
        $res = Join-Path $env:TEMP "lab_fix_$PID.txt"; Remove-Item $res -ErrorAction SilentlyContinue
        $body = foreach ($c in $cmds) {
            $q = $c -replace "'", "''"
            "if (-not `$bad) { try { `$global:LASTEXITCODE = 0; `$o = `$($c) 2>&1 | Out-String; if (`$LASTEXITCODE) { `$bad = 1; 'LỖI (mã ' + `$LASTEXITCODE + '): $q ' + `$o.Trim() } } catch { `$bad = 1; 'LỖI: $q ' + `$_.Exception.Message } }"
        }
        $script = "& { `$bad = 0`n$($body -join "`n") } *> '$res'; Write-Host 'Xong. Đóng cửa sổ này.'; Start-Sleep 2"
        $enc = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($script))
        try { Start-Process powershell -Verb RunAs -Wait -ArgumentList @("-NoProfile", "-ExecutionPolicy", "Bypass", "-EncodedCommand", $enc) }
        catch { Bad "Không mở được cửa sổ admin (UAC bị từ chối?)"; return $false }
        if (-not (Test-Path $res)) { Bad "Cửa sổ admin không chạy xong (không có $res)"; return $false }
        $errs = @(Get-Content $res | Where-Object { $_ -match '^LỖI' }); Remove-Item $res -ErrorAction SilentlyContinue
        foreach ($e in $errs) { Bad "  $e" }
        return ($errs.Count -eq 0)
    }
    try { foreach ($c in $cmds) { Invoke-Expression $c } ; return $true }
    catch { Bad "lệnh lỗi: $($_.Exception.Message)"; return $false }
}

# ---------------------------------------------------------------- cấu hình
function ReadKV([string]$path) {
    $h = @{}
    if (Test-Path $path) {
        foreach ($line in Get-Content -Path $path -Encoding UTF8) {
            if ($line -match '^\s*([A-Za-z0-9_]+)=([^#]*)') { $h[$Matches[1]] = $Matches[2].Trim().Trim('"') }
        }
    }
    return $h
}
function SetConf([string]$k, [string]$v) {
    if (-not (Test-Path $ConfPath)) { Copy-Item (Join-Path $HostDir "lab.conf.example") $ConfPath }
    $lines = @(Get-Content -Path $ConfPath -Encoding UTF8)
    $found = $false
    for ($i = 0; $i -lt $lines.Count; $i++) { if ($lines[$i] -match "^$k=") { $lines[$i] = "$k=$v"; $found = $true } }
    if (-not $found) { $lines += "$k=$v" }
    Set-Content -Path $ConfPath -Value $lines -Encoding UTF8
}
function LoadConf {
    $old = Join-Path $HostDir "host\lab.conf"     # lab.conf của bản cũ nằm ở host\
    if (-not (Test-Path $ConfPath) -and (Test-Path $old)) { Move-Item $old $ConfPath; Warn "Đã chuyển host\lab.conf → $ConfPath" }
    if (-not (Test-Path $ConfPath)) {
        Copy-Item (Join-Path $HostDir "lab.conf.example") $ConfPath
        Warn "Chưa có lab.conf, đã tạo từ lab.conf.example: $ConfPath (sửa VM_IP, VM_USER, VMX_PATH)"
    }
    $c = ReadKV $ConfPath
    $script:VmIp = $c["VM_IP"]; $script:VmUser = $c["VM_USER"]; $script:SshKey = $c["SSH_KEY"]
    $script:Virt = $c["VIRT"]; $script:VmxPath = $c["VMX_PATH"]; $script:VboxName = $c["VBOX_NAME"]
    $script:MaxParallel = 3; if ($c["MAX_PARALLEL"]) { $script:MaxParallel = [int]$c["MAX_PARALLEL"] }
    $home2 = if ($env:USERPROFILE) { $env:USERPROFILE } else { $HOME }
    if (-not $script:SshKey) { $script:SshKey = Join-Path $home2 ".ssh\id_ed25519" }
    if (-not $script:Virt) { $script:Virt = "auto" }
    $pd = $c["PULL_DIR"]; if (-not $pd) { $pd = "sandbox_pull" }
    if (-not [IO.Path]::IsPathRooted($pd)) { $pd = Join-Path $HostDir $pd }
    $script:PullDir = $pd
    $sd = $c["SAMPLES_DIR"]; if (-not $sd) { $sd = Join-Path $home2 "sandbox_samples" }
    if ($sd.StartsWith("~")) { $sd = $home2 + $sd.Substring(1) }
    $script:SamplesDir = $sd
}
$Prof = ReadKV $ProfilePath
function PI([string]$k) { return [int]$Prof[$k] }

function Target { return "$($script:VmUser)@$($script:VmIp)" }
# accept-new: lần đầu tự nhận host key của Ubuntu (mạng Host-only riêng); về sau key đổi thì vẫn báo lỗi như thường
function SshArgs { $a = @("-o", "ConnectTimeout=5", "-o", "ServerAliveInterval=15", "-o", "StrictHostKeyChecking=accept-new"); if (Test-Path $script:SshKey) { $a += @("-i", $script:SshKey) }; return $a }
function RemoteOk([string]$cmd) {
    if (-not (Get-Command ssh -ErrorAction SilentlyContinue)) { return $false }
    $a = (SshArgs) + @("-o", "BatchMode=yes", (Target), $cmd); & ssh @a 2>$null | Out-Null
    return ($LASTEXITCODE -eq 0)
}
function SshOk { return (RemoteOk "true") }
function SbxInstalled { return (RemoteOk "test -f /etc/iot-sandbox.conf") }
# SbxCheck: sandbox check trong Ubuntu ($script:Quiet: cờ -q, chỉ in mục hỏng). $true nếu đạt hết
function SbxCheck([string]$extra = "") {
    $c = "LAB_NAT=1 sandbox check" + $(if ($script:Quiet) { " -q" } else { "" }) + $(if ($extra) { " $extra" } else { "" })
    NatCard on; try { return ((Rsh $c) -eq 0) } finally { NatCard off }
}
# Lệnh tương tác qua SSH (bảng trạng thái, mật khẩu sudo): chạy thẳng trên console, không qua ống dẫn của PowerShell
function Rsh([string]$cmd) {
    $a = (SshArgs) + @("-t", (Target), $cmd)
    $argStr = ($a | ForEach-Object { if ($_ -match '[\s"]') { '"' + ($_ -replace '"', '\"') + '"' } else { $_ } }) -join " "
    $p = Start-Process -FilePath (Get-Command ssh).Source -ArgumentList $argStr -NoNewWindow -Wait -PassThru
    return $p.ExitCode
}

# ---------------------------------------------------------------- phần mềm ảo hoá
function FindExe([string[]]$names, [string[]]$paths) {
    foreach ($n in $names) { $g = Get-Command $n -ErrorAction SilentlyContinue; if ($g) { return $g.Source } }
    foreach ($p in $paths) { if ($p -and (Test-Path $p)) { return $p } }
    return $null
}
function DetectVirt {
    $pf86 = ${env:ProgramFiles(x86)}; $pf = $env:ProgramFiles
    $script:Vmrun = FindExe @("vmrun") @("$pf86\VMware\VMware Workstation\vmrun.exe", "$pf\VMware\VMware Workstation\vmrun.exe")
    $script:VmPlayer = FindExe @("vmplayer") @("$pf86\VMware\VMware Player\vmplayer.exe", "$pf86\VMware\VMware Workstation\vmplayer.exe")
    $script:VBoxM = FindExe @("VBoxManage") @("$pf\Oracle\VirtualBox\VBoxManage.exe")
    $script:Vnetlib = FindExe @("vnetlib64", "vnetlib") @("$pf86\VMware\VMware Workstation\vnetlib64.exe", "$pf86\VMware\VMware Workstation\vnetlib.exe")
    switch ($script:Virt) {
        "vmware" { $script:Mode = "vmware" } "virtualbox" { $script:Mode = "virtualbox" } "ssh" { $script:Mode = "ssh" }
        default {
            if ($script:Vmrun) { $script:Mode = "vmware" }
            elseif ($script:VmPlayer) { $script:Mode = "ssh" }
            elseif ($script:VBoxM) { $script:Mode = "virtualbox" }
            else { $script:Mode = "none" }
        }
    }
}
function VmRunning {
    switch ($script:Mode) {
        "vmware" { return (@(& $script:Vmrun list 2>$null) -match [regex]::Escape($script:VmxPath)).Count -gt 0 }
        "virtualbox" { return (@(& $script:VBoxM list runningvms 2>$null) -match [regex]::Escape("`"$($script:VboxName)`"")).Count -gt 0 }
        default { return (SshOk) }
    }
}
function VmxGet([string]$k) {
    if (-not $script:VmxPath -or -not (Test-Path $script:VmxPath)) { return $null }
    foreach ($l in Get-Content $script:VmxPath) { if ($l -match "^$([regex]::Escape($k))\s*=\s*`"(.*)`"") { $v = $Matches[1] } }
    return $v
}
# VmxSet: sửa / thêm dòng `khoá = "giá trị"` trong file .vmx (chỉ khi máy tắt; VMware ghi đè .vmx lúc máy chạy).
# Đọc - sửa - ghi trong CÙNG 1 lần thử: vmware-vmx vừa tắt vẫn giữ .vmx vài giây ("being used by another process") thì
# thử lại cả lượt tới 30 s; đọc không ra file .vmx hợp lệ thì không ghi gì. Bản cũ: <tên>.vmx.bak
function VmxSet([hashtable]$kv) {
    $end = (Get-Date).AddSeconds(30)
    while ($true) {
        try {
            # đọc / ghi theo đúng .encoding khai trong file (VMware trên Windows thường để windows-1252), giữ CRLF
            $bytes = [IO.File]::ReadAllBytes($script:VmxPath)
            $enc = New-Object Text.UTF8Encoding $false
            if ([Text.Encoding]::ASCII.GetString($bytes) -match '(?m)^\.encoding\s*=\s*"([^"]+)"') { try { $enc = [Text.Encoding]::GetEncoding($Matches[1]) } catch { } }
            $lines = New-Object Collections.Generic.List[string]
            foreach ($l in ($enc.GetString($bytes) -split "`r?`n")) { $lines.Add($l) }
            while ($lines.Count -gt 0 -and $lines[$lines.Count - 1] -eq "") { $lines.RemoveAt($lines.Count - 1) }
            if (-not ($lines | Where-Object { $_ -match '^config\.version\s*=' })) { Bad "$($script:VmxPath) không giống file .vmx (thiếu config.version): không sửa"; return $false }
            foreach ($k in $kv.Keys) {
                $i = -1; for ($j = 0; $j -lt $lines.Count; $j++) { if ($lines[$j] -match "^$([regex]::Escape($k))\s*=") { $i = $j } }
                $new = "$k = `"$($kv[$k])`""
                if ($i -ge 0) { $lines[$i] = $new } else { $lines.Add($new) }
            }
            [IO.File]::WriteAllBytes("$($script:VmxPath).bak", $bytes)
            [IO.File]::WriteAllText($script:VmxPath, (($lines -join "`r`n") + "`r`n"), $enc)
            return $true
        } catch {
            # lỗi .NET đến dưới dạng MethodInvocationException bọc IOException: xét lỗi trong cùng
            $ex = $_.Exception; while ($ex.InnerException) { $ex = $ex.InnerException }
            if ($ex -isnot [IO.IOException] -or (Get-Date) -gt $end) {
                Bad "Không sửa được $($script:VmxPath) ($($ex.Message)). VMware còn giữ file thì đóng tab máy này trong VMware Workstation rồi chạy lại doctor."
                return $false
            }
            Start-Sleep 1
        }
    }
}
# VmShape: @(vCPU, RAM MB) đang cấp cho máy Ubuntu (đọc .vmx / VBoxManage), @(0, 0) nếu không biết
function VmShape {
    if ($script:Mode -eq "vmware" -and $script:VmxPath -and (Test-Path $script:VmxPath)) {
        $c = VmxGet "numvcpus"; $m = VmxGet "memsize"
        return @($(if ($c) { [int]$c } else { 1 }), $(if ($m) { [int]$m } else { 0 }))
    }
    if ($script:Mode -eq "virtualbox" -and $script:VboxName) {
        $info = @(& $script:VBoxM showvminfo $script:VboxName --machinereadable 2>$null)
        $c = ($info | Where-Object { $_ -match '^cpus=(\d+)' } | ForEach-Object { [int]$Matches[1] } | Select-Object -First 1)
        $m = ($info | Where-Object { $_ -match '^memory=(\d+)' } | ForEach-Object { [int]$Matches[1] } | Select-Object -First 1)
        return @([int]$c, [int]$m)
    }
    return @(0, 0)
}
# VmPowerOff [máy]: tắt mềm máy Ubuntu (hoặc 1 .vmx / tên VirtualBox khác), chờ tối đa 2 phút; không tắt được thì hỏi tắt cứng
function VmPowerOff([string]$vm = "") {
    $isVmx = ($script:Mode -eq "vmware")
    if (-not $vm) { $vm = if ($isVmx) { $script:VmxPath } else { $script:VboxName } }
    $running = { if ($isVmx) { (@(& $script:Vmrun list 2>$null) -match [regex]::Escape($vm)).Count -gt 0 } else { (@(& $script:VBoxM list runningvms 2>$null) -match [regex]::Escape("`"$vm`"")).Count -gt 0 } }
    if (-not (& $running)) { return $true }
    Say "  Tắt mềm máy ảo $vm ..."
    if ($isVmx) { & $script:Vmrun -T ws stop $vm soft 2>$null | Out-Null } else { & $script:VBoxM controlvm $vm acpipowerbutton 2>$null | Out-Null }
    $end = (Get-Date).AddMinutes(2); while ((& $running) -and (Get-Date) -lt $end) { Start-Sleep 2 }
    if (-not (& $running)) {
        # vmrun list hết tên máy nhưng vmware-vmx còn vài giây mới thoát (vẫn giữ .vmx): chờ tiến trình của đúng máy này
        if ($isVmx) {
            $end = (Get-Date).AddSeconds(30)
            while ((Get-Date) -lt $end -and @(Get-CimInstance Win32_Process -Filter "Name='vmware-vmx.exe'" -ErrorAction SilentlyContinue | Where-Object { $_.CommandLine -like "*$vm*" }).Count -gt 0) { Start-Sleep 1 }
        }
        return $true
    }
    if (-not (AskYN "  Máy ảo chưa tắt sau 2 phút (thiếu VMware Tools / đang bận). Tắt cứng (như rút điện)?" "n")) { return $false }
    if ($isVmx) { & $script:Vmrun -T ws stop $vm hard 2>$null | Out-Null } else { & $script:VBoxM controlvm $vm poweroff 2>$null | Out-Null }
    Start-Sleep 3
    return (-not (& $running))
}
# RestartWindows: tắt mềm mọi máy ảo VMware / VirtualBox đang chạy rồi khởi động lại Windows sau 3 s (huỷ: shutdown /a)
function RestartWindows {
    $vms = @(); $mode0 = $script:Mode
    if ($script:Vmrun) { $vms += @(& $script:Vmrun list 2>$null | Where-Object { $_ -match '\.vmx$' }) }
    foreach ($v in $vms) { $script:Mode = "vmware"; if (-not (VmPowerOff $v)) { $script:Mode = $mode0; Warn "Máy ảo $v chưa tắt: không khởi động lại. Tắt tay rồi khởi động lại Windows."; return } }
    if ($script:VBoxM) {
        foreach ($v in @(& $script:VBoxM list runningvms 2>$null | ForEach-Object { ($_ -split '"')[1] })) {
            $script:Mode = "virtualbox"; if (-not (VmPowerOff $v)) { $script:Mode = $mode0; Warn "Máy ảo $v chưa tắt: không khởi động lại."; return }
        }
    }
    $script:Mode = $mode0
    Say "PS> shutdown /r /t 3"
    shutdown /r /t 3 /c "lab.ps1: khởi động lại để tắt Hyper-V/VBS. Huỷ: shutdown /a"
    if ($LASTEXITCODE -ne 0) { Bad "shutdown lỗi (mã $LASTEXITCODE): tự khởi động lại Windows"; return }
    Say "Windows khởi động lại sau 3 giây (huỷ: shutdown /a). Xong thì chạy lại: .\lab.ps1 doctor"
    exit 0
}
# ---------------------------------------------------------------- Hyper-V / VBS
# 2026-10-24: tắt VBS khi Windows Hello ESS đang bật làm mất PIN (khoá PIN nằm trong VBS), phải vào WinRE mới đăng nhập
# lại được. Nên: KHÔNG BAO GIỜ đụng SecureBiometrics / WindowsHello / KeyGuard / PassportForWork / LsaCfgFlags / policy;
# chỉ tắt khi người dùng đã tự gỡ Windows Hello và chạy với -ConfirmHelloRemoved; sao lưu trước, có `hyperv-restore`.
$DgKey = "HKLM:\SYSTEM\CurrentControlSet\Control\DeviceGuard"
$HvBackup = Join-Path $HostDir "hyperv_backup.json"
$HvFeats = @("Microsoft-Hyper-V-All", "VirtualMachinePlatform", "HypervisorPlatform", "Containers-DisposableClientVM")
function RegVal([string]$k, [string]$n) { try { return (Get-ItemProperty -Path $k -Name $n -ErrorAction Stop).$n } catch { return $null } }
# chạy trong cửa sổ admin trước bcdedit: ổ hệ thống có BitLocker thì treo 1 lần khởi động (đổi BCD khi BitLocker bật làm
# lần khởi động sau đòi recovery key). Không đọc được trạng thái thì dừng (Fix dừng ở lệnh lỗi đầu tiên)
$BitLockerCmd = @'
$d = $env:SystemDrive
if (Get-Command Get-BitLockerVolume -ErrorAction SilentlyContinue) { $on = "$((Get-BitLockerVolume -MountPoint $d -ErrorAction Stop).ProtectionStatus)" -eq "On" }
else { $s = manage-bde -status $d | Out-String; if ($LASTEXITCODE) { throw "manage-bde -status lỗi: $s" }; $on = $s -match 'Protection On' }
if ($on) { manage-bde -protectors -disable $d -RebootCount 1 }
'@
function HyperVOff([int]$vbs) {
    $sc = "$DgKey\Scenarios"
    # chỉ đọc để cảnh báo; lab không sửa các khoá này
    $ess = (RegVal "$sc\SecureBiometrics" "Enabled") -eq 1
    if ($ess) { Warn "Windows Hello Enhanced Sign-in Security (ESS) đang bật: khoá PIN / khuôn mặt / vân tay nằm trong VBS; tắt VBS là KHÔNG đăng nhập được bằng chúng." }
    if ((RegVal "$sc\WindowsHello" "Enabled") -eq 1 -or (RegVal "$sc\KeyGuard\Status" "IsSecureKernelRunning") -eq 1) { Warn "Windows Hello / KeyGuard đang dùng VBS (secure kernel đang chạy)." }
    $cg = RegVal "HKLM:\SYSTEM\CurrentControlSet\Control\Lsa" "LsaCfgFlags"
    if ($cg) { Warn "Credential Guard có cấu hình (LsaCfgFlags=$cg): lab không đụng; tắt theo hướng dẫn Microsoft cho Credential Guard." }
    foreach ($p in @("HKLM:\SOFTWARE\Policies\Microsoft\Windows\DeviceGuard", "HKLM:\SOFTWARE\Policies\Microsoft\PassportForWork")) {
        if (Test-Path $p) { Warn "Có policy $p (Group Policy / tổ chức quản lý): lab không đụng; policy có thể bật lại VBS." }
    }
    if (($ess -or $vbs -eq 2) -and -not $ConfirmHelloRemoved) {
        Info "  Lab KHÔNG tự tắt khi ESS / VBS đang chạy. Muốn tắt (tuỳ chọn) thì làm tay trước:"
        Info "    1. Nhớ MẬT KHẨU tài khoản Microsoft (hoặc local) và thử đăng nhập bằng mật khẩu; lúc khởi động lại cần internet."
        Info "    2. Settings → Accounts → Sign-in options: tắt 'For improved security, only allow Windows Hello sign-in for Microsoft accounts'."
        Info "    3. Cùng trang: xoá PIN (Windows Hello), Facial recognition, Fingerprint recognition."
        Info "    4. Cùng trang: tắt Enhanced Sign-in Security (mục 'Sign in with an external camera or fingerprint reader')."
        Info "    5. Khởi động lại, đăng nhập bằng mật khẩu, rồi: .\lab.ps1 doctor -ConfirmHelloRemoved"
        Info "  Không tắt cũng được: VMware chạy trên Hyper-V, chỉ chậm hơn."
        return
    }
    if ($ess) { Warn "Có -ConfirmHelloRemoved nhưng SecureBiometrics vẫn Enabled=1 (ESS chưa tắt): không tắt Hyper-V. Làm lại bước 4 rồi khởi động lại."; return }
    Warn "Tắt Hyper-V thì WSL2, Docker Desktop, Windows Sandbox NGỪNG chạy cho tới khi bật lại; Memory integrity cũng tắt. Quay lại: .\lab.ps1 hyperv-restore"
    Warn "BitLocker: giữ sẵn recovery key (https://account.microsoft.com/devices/recoverykey). Lab tạm treo BitLocker 1 lần khởi động trước khi đổi bcdedit."
    $feats = ($HvFeats | ForEach-Object { "'$_'" }) -join ", "
    # sao lưu giá trị cũ trước mọi thay đổi; đã có file thì giữ (chạy lại không ghi đè bằng giá trị đã tắt)
    $backup = @'
if (-not (Test-Path '__BK__')) {
    $lt = [string](@(bcdedit /enum '{current}') -match '^hypervisorlaunchtype' -replace '^hypervisorlaunchtype\s+', '')
    if ($LASTEXITCODE) { throw 'bcdedit /enum lỗi' }
    [ordered]@{
        time = (Get-Date).ToString('s'); hypervisorlaunchtype = $lt
        EnableVirtualizationBasedSecurity = (Get-ItemProperty '__DG__' -ErrorAction SilentlyContinue).EnableVirtualizationBasedSecurity
        HVCI = (Get-ItemProperty '__DG__\Scenarios\HypervisorEnforcedCodeIntegrity' -ErrorAction SilentlyContinue).Enabled
        features = @(Get-WindowsOptionalFeature -Online | Where-Object { $_.State -eq 'Enabled' -and $_.FeatureName -in @(__FEATS__) } | ForEach-Object { $_.FeatureName })
    } | ConvertTo-Json | Set-Content -Encoding UTF8 '__BK__'
}
if (-not (Get-Content '__BK__' -Raw | ConvertFrom-Json).time) { throw 'sao lưu __BK__ hỏng' }
'@
    $backup = $backup.Replace("__BK__", ($HvBackup -replace "'", "''")).Replace("__DG__", $DgKey).Replace("__FEATS__", $feats)
    $cmds = @($backup, $BitLockerCmd, "bcdedit /set hypervisorlaunchtype off")
    # Windows Home không có Microsoft-Hyper-V-All: Disable thẳng tên đó ném lỗi kết thúc, nên chỉ tắt cái đang bật
    $cmds += "Get-WindowsOptionalFeature -Online | Where-Object { `$_.State -eq 'Enabled' -and `$_.FeatureName -in @($feats) } | Disable-WindowsOptionalFeature -Online -NoRestart | Out-Null"
    $cmds += "reg add HKLM\SYSTEM\CurrentControlSet\Control\DeviceGuard /v EnableVirtualizationBasedSecurity /t REG_DWORD /d 0 /f"
    $cmds += "reg add HKLM\SYSTEM\CurrentControlSet\Control\DeviceGuard\Scenarios\HypervisorEnforcedCodeIntegrity /v Enabled /t REG_DWORD /d 0 /f"
    $cmds += "if (-not ((bcdedit /enum '{current}') -match 'hypervisorlaunchtype\s+Off')) { throw 'bcdedit {current} vẫn chưa có hypervisorlaunchtype Off' }"
    if (Fix "sao lưu ra $HvBackup, treo BitLocker 1 lần khởi động (nếu có), tắt hypervisor, nền tảng máy ảo, VBS, Memory integrity" $cmds -Admin) {
        Warn "Đã tắt. Cần KHỞI ĐỘNG LẠI Windows. Không đăng nhập được: README mục 10.9 'Không đăng nhập được sau khi tắt Hyper-V/VBS'."
        if (AskYN "  Khởi động lại Windows ngay? (máy ảo đang chạy được tắt mềm trước; lưu việc đang làm dở)" "n") { RestartWindows }
        else { Info "  Tự khởi động lại sau, rồi chạy lại: .\lab.ps1 doctor" }
    }
}
# HyperVRestore (lệnh hyperv-restore): đặt lại hypervisor / VBS / HVCI / tính năng theo hyperv_backup.json;
# không có file thì theo mặc định Windows (hypervisorlaunchtype auto, VBS=1, HVCI=1)
function HyperVRestore {
    Step "Khôi phục Hyper-V / VBS"
    $b = $null
    if (Test-Path $HvBackup) {
        try { $b = Get-Content $HvBackup -Raw -Encoding UTF8 | ConvertFrom-Json } catch { Bad "Đọc $HvBackup lỗi: $($_.Exception.Message)"; return }
        Info "  Bản sao lưu $HvBackup (lúc $($b.time)): hypervisorlaunchtype='$($b.hypervisorlaunchtype)', VBS=$($b.EnableVirtualizationBasedSecurity), HVCI=$($b.HVCI), tính năng: $(@($b.features) -join ', ')"
    } else { Warn "Không có ${HvBackup}: dùng mặc định Windows (hypervisorlaunchtype auto, VBS=1, HVCI=1), không bật lại tính năng nào" }
    $lt = "auto"; if ($b -and "$($b.hypervisorlaunchtype)" -match '^(auto|off)$') { $lt = "$($b.hypervisorlaunchtype)".ToLower() }
    $v = 1; if ($b -and $null -ne $b.EnableVirtualizationBasedSecurity) { $v = [int]$b.EnableVirtualizationBasedSecurity }
    $h = 1; if ($b -and $null -ne $b.HVCI) { $h = [int]$b.HVCI }
    $cmds = @($BitLockerCmd, "bcdedit /set hypervisorlaunchtype $lt")
    $cmds += "reg add HKLM\SYSTEM\CurrentControlSet\Control\DeviceGuard /v EnableVirtualizationBasedSecurity /t REG_DWORD /d $v /f"
    $cmds += "reg add HKLM\SYSTEM\CurrentControlSet\Control\DeviceGuard\Scenarios\HypervisorEnforcedCodeIntegrity /v Enabled /t REG_DWORD /d $h /f"
    foreach ($f in @($b.features | Where-Object { $HvFeats -contains $_ })) { $cmds += "Enable-WindowsOptionalFeature -Online -FeatureName $f -All -NoRestart | Out-Null" }
    if (Fix "treo BitLocker 1 lần khởi động (nếu có), đặt lại Hyper-V / VBS như trước khi lab tắt (cần khởi động lại)" $cmds -Admin) {
        if (Test-Path $HvBackup) { Move-Item $HvBackup "$HvBackup.restored-$(Get-Date -Format yyyyMMdd-HHmmss)" -Force }
        Warn "Đã đặt lại. Cần KHỞI ĐỘNG LẠI Windows."
        if (AskYN "  Khởi động lại Windows ngay? (máy ảo đang chạy được tắt mềm trước; lưu việc đang làm dở)" "n") { RestartWindows }
        else { Info "  Tự khởi động lại sau." }
    }
}
# UpgradeVm: tắt máy Ubuntu nếu đang chạy, đặt số vCPU / RAM, rồi bật lại nếu trước đó đang chạy
function UpgradeVm([int]$c, [int]$m) {
    $was = VmRunning
    if ($was -and -not (VmPowerOff)) { Bad "Chưa tắt được máy Ubuntu: không sửa cấu hình. Tắt tay rồi chạy lại doctor."; return $false }
    if ($script:Mode -eq "vmware") {
        if (-not (VmxSet @{ "numvcpus" = "$c"; "cpuid.coresPerSocket" = "$c"; "memsize" = "$m" })) { return $false }
        Ok "Đã đặt $c vCPU / $m MB trong $($script:VmxPath) (bản cũ: .vmx.bak)"
    } else {
        & $script:VBoxM modifyvm $script:VboxName --cpus $c --memory $m
        if ($LASTEXITCODE -ne 0) { Bad "VBoxManage modifyvm lỗi"; return $false }
        Ok "Đã đặt $c vCPU / $m MB cho máy VirtualBox $($script:VboxName)"
    }
    if ($was) {
        Say "  Bật lại máy Ubuntu..."
        if ($script:Mode -eq "vmware") { & $script:Vmrun -T ws start $script:VmxPath nogui } else { & $script:VBoxM startvm $script:VboxName --type headless }
    }
    return $true
}
# GuestVar: biến guestinfo.sbx.<tên> mà Ubuntu ghi lúc khởi động (setup/guestinfo.sh): đọc được không cần mật khẩu,
# chỉ khi VMware Tools (open-vm-tools) đang chạy trong máy
function GuestVar([string]$n) {
    if ($script:Mode -ne "vmware" -or -not $script:VmxPath -or -not (Test-Path $script:VmxPath)) { return "" }
    $v = (& $script:Vmrun -T ws readVariable $script:VmxPath guestVar "sbx.$n" 2>$null | Out-String).Trim()
    if ($LASTEXITCODE -ne 0 -or $v -match '^Error') { return "" }
    return $v
}
# UserCandidates: user Ubuntu có thể dùng: guestinfo (user chủ sandbox trước, rồi mọi user đăng nhập được), mục trong
# ~/.ssh/config của laptop có HostName = VM_IP, rồi VM_USER đang ghi
function UserCandidates {
    $l = @((GuestVar "user")) + @((GuestVar "users") -split ',')
    $cfg = Join-Path $HOME ".ssh\config"
    if ((Test-Path $cfg) -and $script:VmIp) {
        $hn = ""; $us = ""
        foreach ($line in (@(Get-Content $cfg) + "Host __end__")) {
            if ($line -match '^\s*Host\s') { if ($hn -eq $script:VmIp -and $us) { $l += $us }; $hn = ""; $us = "" }
            elseif ($line -match '^\s*HostName\s+(\S+)') { $hn = $Matches[1] }
            elseif ($line -match '^\s*User\s+(\S+)') { $us = $Matches[1] }
        }
    }
    $l += $script:VmUser
    return @($l | Where-Object { $_ -match '^[a-z_][a-z0-9_-]*$' } | Select-Object -Unique)
}
# AskUser: nhiều user → chọn bằng ↑/↓ (thêm "Gõ tên khác..."); 1 user → hỏi gõ, mặc định user đó
function AskUser {
    $re = '^[a-z_][a-z0-9_-]*$'
    $list = UserCandidates
    if ($list.Count -le 1) { return (AskStr "User đăng nhập Ubuntu (Enter: giữ nguyên)" $(if ($list.Count) { $list[0] } else { "sandbox" }) $re) }
    $def = [Math]::Max(1, [Array]::IndexOf($list, $script:VmUser) + 1)
    $c = Choose "User đăng nhập Ubuntu?" $def (@($list) + "Gõ tên khác...")
    if ($c -le $list.Count) { return $list[$c - 1] }
    return (AskStr "User đăng nhập Ubuntu" $script:VmUser $re)
}
# GuestFill: Ubuntu báo user khác VM_USER trong lab.conf → hỏi rồi ghi
function GuestFill {
    $u = GuestVar "user"
    if ($u -and $u -match '^[a-z_][a-z0-9_-]*$' -and $u -ne $script:VmUser) {
        if (AskYN "  Ubuntu (guestinfo) báo user đăng nhập là '$u', lab.conf đang ghi '$($script:VmUser)'. Ghi VM_USER=$u?" "y") { SetConf "VM_USER" $u; $script:VmUser = $u }
    }
}

# ---------------------------------------------------------------- tự tìm máy Ubuntu, IP, đồng bộ code (không điền tay)
# AutoVm: VMX_PATH / VBOX_NAME trống hoặc sai → tìm máy ảo Ubuntu; 1 máy thì ghi luôn vào
# lab.conf, nhiều máy thì hỏi chọn
function AutoVm {
    $c = @()
    if ($script:Mode -eq "vmware") {
        if ($script:VmxPath -and (Test-Path $script:VmxPath)) { return $true }
        $list = @(& $script:Vmrun list 2>$null | Where-Object { $_ -match '\.vmx$' })
        # inventory.vmls: mọi máy từng mở trong VMware Workstation (vmlistN.config = "đường dẫn .vmx")
        $inv = Join-Path $env:APPDATA "VMware\inventory.vmls"
        if (Test-Path $inv) { foreach ($l in Get-Content $inv) { if ($l -match '\.config\s*=\s*"(.+\.vmx)"') { $list += $Matches[1] } } }
        $docs = Join-Path ([Environment]::GetFolderPath("MyDocuments")) "Virtual Machines"
        if (Test-Path $docs) { $list += @(Get-ChildItem -Path $docs -Filter *.vmx -Recurse -ErrorAction SilentlyContinue | ForEach-Object { $_.FullName }) }
        foreach ($f in ($list | Sort-Object -Unique)) {
            if ((Test-Path $f) -and (Select-String -Path $f -Pattern '^guestOS\s*=\s*"ubuntu' -Quiet)) { $c += $f }
        }
        if ($c.Count -eq 0) { Bad "Không tìm thấy máy ảo Ubuntu nào (.vmx, guestOS ubuntu) trong VMware. Tạo máy theo README mục 10."; return $false }
        $f = $c[0]; if ($c.Count -gt 1) { $f = $c[(Choose "Máy ảo Ubuntu sandbox là máy nào?" 1 $c) - 1] }
        SetConf "VMX_PATH" $f; $script:VmxPath = $f; Ok "Máy Ubuntu: $f (đã ghi vào lab.conf)"; return $true
    }
    if ($script:Mode -eq "virtualbox") {
        $all = @(& $script:VBoxM list vms 2>$null | ForEach-Object { ($_ -split '"')[1] })
        if ($script:VboxName -and $all -contains $script:VboxName) { return $true }
        foreach ($n in $all) {
            if ((@(& $script:VBoxM showvminfo $n --machinereadable 2>$null) -match '^ostype="ubuntu').Count -gt 0) { $c += $n }
        }
        if ($c.Count -eq 0) { Bad "VirtualBox không có máy Ubuntu nào. Tạo máy theo README mục 10."; return $false }
        $n = $c[0]; if ($c.Count -gt 1) { $n = $c[(Choose "Máy ảo Ubuntu sandbox là máy nào?" 1 $c) - 1] }
        SetConf "VBOX_NAME" $n; $script:VboxName = $n; Ok "Máy Ubuntu: $n (đã ghi vào lab.conf)"; return $true
    }
    return $true
}
function PortOpen([string[]]$ips, [int]$ms = 1000) {
    $t = @($ips | ForEach-Object { $c = New-Object Net.Sockets.TcpClient; @{ ip = $_; c = $c; a = $c.ConnectAsync($_, 22) } })
    Start-Sleep -Milliseconds $ms
    $open = @($t | Where-Object { $_.a.IsCompleted -and -not $_.a.IsFaulted -and $_.c.Connected } | ForEach-Object { $_.ip })
    $t | ForEach-Object { $_.c.Close() }
    return $open
}
# FindIp: VM_IP không SSH được → hỏi VMware/VirtualBox IP của máy, rồi quét mạng Host-only của laptop tìm cổng 22.
# Máy nào SSH được (hoặc chỉ có 1 máy mở cổng 22) thì ghi VM_IP vào lab.conf.
function FindIp {
    $ips = @(); $old = $script:VmIp
    GuestFill
    $gip = GuestVar "ip"; if ($gip -match '^\d+\.\d+\.\d+\.\d+$') { $ips += $gip }
    if ($script:Mode -eq "vmware" -and $script:VmxPath -and (Test-Path $script:VmxPath)) {
        $ip = (& $script:Vmrun -T ws getGuestIPAddress $script:VmxPath 2>$null | Out-String).Trim()
        if ($ip -match '^\d+\.\d+\.\d+\.\d+$') { $ips += $ip }
    }
    if ($script:Mode -eq "virtualbox" -and $script:VboxName) {
        foreach ($l in (& $script:VBoxM guestproperty enumerate $script:VboxName 2>$null)) {
            if ($l -match 'Net/\d+/V4/IP' -and $l -match '(\d+\.\d+\.\d+\.\d+)' -and -not $Matches[1].StartsWith("10.0.2.")) { $ips += $Matches[1] }
        }
    }
    # mạng Host-only của laptop (VMware VMnet*, VirtualBox Host-Only): quét .2-.254 cổng 22 song song, ~1 s
    $nets = @(Get-NetIPAddress -AddressFamily IPv4 -ErrorAction SilentlyContinue | Where-Object { $_.InterfaceAlias -match 'VMnet|VirtualBox' })
    foreach ($n in $nets) {
        $pre = $n.IPAddress -replace '\.\d+$', '.'
        $ips += @(PortOpen @(2..254 | ForEach-Object { "$pre$_" } | Where-Object { $_ -ne $n.IPAddress }))
    }
    # IP nào đúng là của máy Ubuntu: MAC của máy (vmx / VirtualBox) khớp bảng ARP sau khi quét; card Host-only trước NAT
    $macs = VmMacs
    $nb = @(Get-NetNeighbor -AddressFamily IPv4 -ErrorAction SilentlyContinue)
    $mine = @($macs | Sort-Object { $_.nat } | ForEach-Object { $m = $_.mac; $nb | Where-Object { $_.LinkLayerAddress -eq $m } | ForEach-Object { $_.IPAddress } })
    # máy có card Host-only thì không nhận IP của card NAT (NAT bị ngắt trước khi chạy mẫu). Mới bật máy, card NAT có IP
    # trước card Host-only vài giây: bỏ qua NAT, lần dò sau (CmdStart dò lại mỗi 15 s) sẽ thấy Host-only
    $natIps = @($macs | Where-Object { $_.nat } | ForEach-Object { $m = $_.mac; $nb | Where-Object { $_.LinkLayerAddress -eq $m } | ForEach-Object { $_.IPAddress } })
    $skipNat = @($macs | Where-Object { -not $_.nat }).Count -gt 0
    $open = @()
    foreach ($ip in (@($mine) + @($ips) | Select-Object -Unique)) {
        if ($ip -eq $old) { continue }
        if ($skipNat -and $natIps -contains $ip) { Info "  $ip là card NAT của Ubuntu: bỏ qua, chờ card Host-only"; continue }
        $script:VmIp = $ip
        if (SshOk) { SetConf "VM_IP" $ip; Ok "Tìm thấy Ubuntu ở $ip (đã ghi VM_IP vào lab.conf)"; return $true }
        if ((PortOpen @($ip) 800).Count -gt 0) { $open += $ip }
    }
    $script:VmIp = $old
    # chưa chép khoá SSH nên chưa SSH được: nhận IP của chính máy này (theo MAC) đang mở cổng 22, hoặc nếu chỉ 1 máy mở
    # cổng 22 thì nhận luôn; lab doctor sẽ chép khoá
    $pick = @($mine | Where-Object { $open -contains $_ })[0]
    if (-not $pick -and $open.Count -eq 1) { $pick = $open[0] }
    if ($pick) { $script:VmIp = $pick; SetConf "VM_IP" $pick; Ok "Ubuntu ở $pick (cổng 22 mở, chưa SSH được bằng khoá; đã ghi VM_IP vào lab.conf)" }
    return $false
}
# VmMacs: MAC các card mạng của máy Ubuntu (dạng 00-0C-29-.. như Get-NetNeighbor), nat = card NAT
function VmMacs {
    $r = @()
    if ($script:Mode -eq "vmware" -and $script:VmxPath -and (Test-Path $script:VmxPath)) {
        $kv = @{}; foreach ($l in Get-Content $script:VmxPath) { if ($l -match '^(ethernet\d+)\.(\w+)\s*=\s*"(.*)"') { $kv["$($Matches[1]).$($Matches[2])"] = $Matches[3] } }
        foreach ($k in @($kv.Keys | Where-Object { $_ -match '^ethernet\d+\.present$' })) {
            $n = $k -replace '\.present$', ''
            $mac = $kv["$n.generatedAddress"]; if ($kv["$n.address"]) { $mac = $kv["$n.address"] }
            if ($mac) { $r += @{ mac = $mac.ToUpper().Replace(":", "-"); dev = $n; nat = ($kv["$n.connectionType"] -eq "nat" -or $kv["$n.vnet"] -eq "VMnet8") } }
        }
    }
    if ($script:Mode -eq "virtualbox" -and $script:VboxName) {
        $info = @(& $script:VBoxM showvminfo $script:VboxName --machinereadable 2>$null)
        foreach ($l in $info) {
            if ($l -match '^macaddress(\d+)="([0-9A-Fa-f]{12})"') {
                $i = $Matches[1]; $mac = ($Matches[2].ToUpper() -split '(..)' | Where-Object { $_ }) -join "-"
                $r += @{ mac = $mac; dev = $i; nat = (($info -match "^nic$i=`"nat`"").Count -gt 0) }
            }
        }
    }
    return $r
}
# NatCard on|off: cắm / rút card NAT của máy Ubuntu lúc máy đang chạy (vmrun connectNamedDevice / VBoxManage
# setlinkstate): cần Internet (cài gói, kéo Drive) thì cắm, xong việc và trước khi bật worker / chạy mẫu thì rút (yêu cầu
# lab: cả máy không ra Internet khi chạy mẫu). Không phải vào VMware làm tay. SSH đi card Host-only nên không rớt.
# Máy tắt / không có card NAT / chế độ chỉ SSH: không làm gì. on: chờ Ubuntu ra được Internet (tối đa 30 s)
function NatCard([string]$state) {
    if (-not $script:Mode) { DetectVirt }
    if ($script:Mode -notin "vmware", "virtualbox" -or -not (VmRunning)) { return }
    $devs = @(VmMacs | Where-Object { $_.nat })
    if ($devs.Count -eq 0) { return }
    foreach ($d in $devs) {
        if ($script:Mode -eq "vmware") { & $script:Vmrun -T ws $(if ($state -eq "on") { "connectNamedDevice" } else { "disconnectNamedDevice" }) $script:VmxPath $d.dev 2>$null | Out-Null }
        else { & $script:VBoxM controlvm $script:VboxName "setlinkstate$($d.dev)" $state 2>$null | Out-Null }
    }
    if ($state -ne "on") { Info "  (đã rút card NAT: Ubuntu không ra Internet)"; return }
    $end = (Get-Date).AddSeconds(30)
    while (-not (RemoteOk "timeout 3 bash -c 'exec 3<>/dev/tcp/1.1.1.1/443'")) {
        if ((Get-Date) -gt $end) { Warn "Đã cắm card NAT nhưng Ubuntu chưa ra được Internet sau 30 s (mạng NAT của VMware / Wi-Fi laptop?)"; return }
        Start-Sleep 2
    }
    Info "  (đã cắm card NAT tạm: Ubuntu ra được Internet)"
}

# SyncCode: chép code sandbox của laptop (emu/sandbox + hash_list.csv, cả phần sửa chưa commit của file đã có trong git)
# vào repo trong Ubuntu (SBX_REPO), để Ubuntu luôn chạy đúng bản trên laptop, không phải git pull trong đó. git archive
# giữ quyền chạy file; core.autocrlf=false để file ra LF như trong git (không thì script bash trong Ubuntu hỏng vì CRLF);
# gói thành file rồi scp (ống dẫn của PowerShell 5.1 làm hỏng byte). 1 lần mỗi lệnh lab.
$script:Synced = $false
function SyncCode {
    if ($script:Synced) { return }; $script:Synced = $true
    $a = (SshArgs) + @("-o", "BatchMode=yes", (Target), "sed -n 's/^SBX_REPO=//p' /etc/iot-sandbox.conf")
    $rrepo = (@(& ssh @a 2>$null) -join "").Trim().Trim('"')
    if (-not $rrepo) { Warn "Ubuntu chưa cài sandbox (thiếu SBX_REPO trong /etc/iot-sandbox.conf): bỏ qua đồng bộ code"; return }
    if (-not (Get-Command git -ErrorAction SilentlyContinue)) { Warn "Không có git trên laptop: bỏ qua đồng bộ code, Ubuntu chạy code đang có trong đó"; return }
    & git -C $RepoDir rev-parse --git-dir 2>$null | Out-Null
    if ($LASTEXITCODE -ne 0) { Warn "Repo trên laptop không phải bản clone git: bỏ qua đồng bộ code"; return }
    $new = @(& git -C $RepoDir ls-files --others --exclude-standard emu/sandbox 2>$null | Select-Object -First 5)
    if ($new.Count -gt 0) { Warn "File mới chưa git add nên KHÔNG sang Ubuntu: $($new -join ' ')" }
    $rev = (& git -C $RepoDir stash create 2>$null | Out-String).Trim(); if (-not $rev) { $rev = "HEAD" }
    $tar = Join-Path $env:TEMP "lab_sync.tar"
    & git -C $RepoDir -c core.autocrlf=false archive --format=tar -o $tar $rev emu/sandbox outputs/results/hash_list.csv
    if ($LASTEXITCODE -ne 0) { Warn "git archive lỗi: bỏ qua đồng bộ code"; return }
    $a = (SshArgs) + @("-q", $tar, "$(Target):/tmp/lab_sync.tar"); & scp @a
    $ok = $LASTEXITCODE -eq 0
    # GNU tar mặc định đã xoá file cũ rồi mới ghi (inode mới) nên script bash / worker đang chạy dở vẫn đọc bản cũ (thử
    # 2026-10-24: file đang mở thành "(deleted)"). Không --unlink-first: cờ đó xoá cả thư mục đã có → lỗi, mã thoát 2
    if ($ok) { $a = (SshArgs) + @("-o", "BatchMode=yes", (Target), "tar -xf /tmp/lab_sync.tar -C '$rrepo'; r=`$?; rm -f /tmp/lab_sync.tar; exit `$r"); & ssh @a; $ok = $LASTEXITCODE -eq 0 }
    Remove-Item $tar -ErrorAction SilentlyContinue
    if ($ok) { Info "Đã đồng bộ code sandbox của laptop sang Ubuntu ($rrepo)" } else { Warn "Đồng bộ code sang Ubuntu lỗi ($rrepo ghi được không?): Ubuntu có thể đang chạy code cũ" }
}

# FirstInstall: Ubuntu chưa có sandbox → git bundle nhánh hiện tại (commit rồi mới sang; phần chưa commit SyncCode chép
# sau), clone thành ~/Squad_3_IOC (đã có thì giữ), chạy install. nohup + tee bỏ qua SIGHUP: install đổi IP Host-only
# làm rớt SSH thì vẫn chạy tiếp trong Ubuntu (log /tmp/sbx_install.log), không để dpkg bị ngắt giữa chừng.
function FirstInstall {
    $busy = "pgrep -f '^bash .*sandbox_env[.]sh install'"
    if (RemoteOk "$busy >/dev/null") {
        Warn "Lượt cài trước vẫn đang chạy trong Ubuntu: xem tiếp tới khi xong (không cài thêm lượt song song)"
        if ((Rsh "tail -n 30 -f --pid=`$($busy | head -1) /tmp/sbx_install.log") -eq 255) { throw "mất SSH khi đang xem lượt cài" }
        return
    }
    $b = Join-Path $env:TEMP "lab_repo.bundle"
    $br = (& git -C $RepoDir rev-parse --abbrev-ref HEAD).Trim()
    $origin = (& git -C $RepoDir remote get-url origin 2>$null | Out-String).Trim()
    Say "PS> git bundle create $b $br"; & git -C $RepoDir bundle create $b $br
    if ($LASTEXITCODE -ne 0) { throw "git bundle lỗi" }
    $a = (SshArgs) + @("-q", $b, "$(Target):/tmp/lab_repo.bundle"); & scp @a
    $ok = $LASTEXITCODE -eq 0; Remove-Item $b -ErrorAction SilentlyContinue
    if (-not $ok) { throw "scp bundle sang Ubuntu lỗi" }
    $r = "[ -d ~/Squad_3_IOC/.git ] || { git clone -q -b $br /tmp/lab_repo.bundle ~/Squad_3_IOC && git -C ~/Squad_3_IOC remote set-url origin '$origin'; }; rm -f /tmp/lab_repo.bundle; " +
         "set -o pipefail; cd ~/Squad_3_IOC && LAB_NAT=1 nohup bash emu/sandbox/setup/sandbox_env.sh install 2>&1 | (trap '' HUP; exec tee --output-error=warn /tmp/sbx_install.log)"
    if ((Rsh $r) -ne 0) { throw "sandbox_env.sh install lỗi (xem /tmp/sbx_install.log trong Ubuntu)" }
}

# InstallSandbox: Ubuntu chưa có sandbox → hỏi y/N, FirstInstall, rồi kiểm lại (SSH rớt vì IP đổi thì tự dò IP mới).
# $true nếu cài xong và kiểm đạt. Doctor và e2e (Ensure) dùng chung
function InstallSandbox {
    Bad "Ubuntu chưa cài sandbox (chưa có /etc/iot-sandbox.conf)"
    NatCard on
    try { $ok = Fix "chép repo của laptop sang ~/Squad_3_IOC trong Ubuntu (git bundle: repo private, Ubuntu không clone được) rồi chạy sandbox_env.sh install, hiện tiến trình tại đây (vài phút tới vài chục phút)" @("FirstInstall") }
    finally { NatCard off }
    if (-not $ok) { return $false }
    if (-not ((SshOk) -or (FindIp))) { Warn "Mất SSH sau khi cài (sandbox_env.sh đổi sang IP cố định Host-only) và chưa dò lại được: chạy lại mục 1"; return $false }
    $script:Fails--
    if (SbxCheck) { return $true }
    $script:Fails++; return $false
}

# ---------------------------------------------------------------- doctor
function Doctor {
    LoadConf; DetectVirt
    Say "lab doctor (lab.conf: $ConfPath, nhật ký: $LogPath)"

    Step "CPU, RAM, ổ đĩa của laptop"
    $cpu = @(Get-CimInstance Win32_Processor)
    $cores = ($cpu | Measure-Object -Property NumberOfCores -Sum).Sum
    $threads = ($cpu | Measure-Object -Property NumberOfLogicalProcessors -Sum).Sum
    $cs = Get-CimInstance Win32_ComputerSystem
    $mem = [int]($cs.TotalPhysicalMemory / 1MB)
    $allowed = 4
    if ($cores -ge (PI "VCPU_MIN")) { Ok "CPU $cores nhân / $threads luồng" }
    else { Warn "CPU chỉ $cores nhân (cần ≥ $(PI 'VCPU_MIN')): mỗi máy IoT QEMU chiếm gần trọn 1 nhân. Đề nghị chạy ít máy IoT cùng lúc."; $allowed = 2 }
    if ($mem -ge (PI "LAPTOP_RAM_MIN")) { Ok "RAM laptop $mem MB" }
    else { Warn "RAM laptop $mem MB (< 16 GB): Windows chiếm khoảng $(PI 'WINDOWS_RESERVE') MB, cấp 8 GB cho VMware sẽ làm laptop chậm hoặc dùng swap." }
    AutoVm | Out-Null
    $shape = VmShape; $vcpus = $shape[0]; $vmmem = $shape[1]
    if ($vmmem -gt 0) { Say "  Máy ảo Ubuntu ($($script:VmxPath)$($script:VboxName)): $vmmem MB RAM, $vcpus vCPU" }
    # Đề xuất cấu hình (DECISIONS D13: 4 vCPU, 8 GB) trong sức laptop: chừa ≥ nửa số luồng và WINDOWS_RESERVE + 2 GB
    # RAM cho Windows; không bao giờ đề xuất thấp hơn mức đang có
    $tCpu = [Math]::Max($vcpus, [Math]::Min(4, [Math]::Max(1, [int][Math]::Floor($threads / 2))))
    $tMem = [Math]::Max($vmmem, [Math]::Min(8192, $mem - (PI "WINDOWS_RESERVE") - 2048))
    $tMem = [int]([Math]::Floor($tMem / 4) * 4)          # VMware: memsize là bội số 4 MB
    if ($vmmem -gt 0 -and ($tCpu -gt $vcpus -or $tMem -gt $vmmem)) {
        Warn "Máy ảo Ubuntu đang $vcpus vCPU / $vmmem MB; đề xuất $tCpu vCPU / $tMem MB (laptop $threads luồng / $mem MB)"
        if (AskYN "  Nâng máy ảo lên $tCpu vCPU / $tMem MB? (đang chạy thì tắt mềm, sửa xong bật lại)" "y") {
            if (UpgradeVm $tCpu $tMem) { $vcpus = $tCpu; $vmmem = $tMem }
        }
    }
    $vmTotal = 0
    if (SshOk) {
        $a = (SshArgs) + @("-o", "BatchMode=yes", (Target), "awk '/^MemTotal:/{print int(`$2/1024)}' /proc/meminfo; nproc")
        $out = @(& ssh @a 2>$null)
        if ($out.Count -ge 2) { $vmTotal = [int]$out[0]; $vcpus = [int]$out[1]; Say "  Ubuntu báo: MemTotal $vmTotal MB, $vcpus vCPU (đo qua SSH)" }
    }
    if ($vmTotal -gt 0) {
        if ($vmTotal -lt (PI "RAM_OK_TWO")) { $allowed = 1 } elseif ($vmTotal -lt (PI "RAM_OK_ALL")) { $allowed = [Math]::Min($allowed, 2) }
    } elseif ($vmmem -gt 0) {
        if ($vmmem -lt 6144) { $allowed = 1 } elseif ($vmmem -lt 8192) { $allowed = [Math]::Min($allowed, 2) }
    }
    $q = @((PI "QEMU_RSS_ARM"), (PI "QEMU_RSS_MIPS"), (PI "QEMU_RSS_MIPSEL"), (PI "QEMU_RSS_X86")) | Sort-Object -Descending
    $base = PI "UBUNTU_BASE"; $ex = PI "PER_CHIP_EXTRA"
    $need1 = $base + $q[0] + $ex; $need2 = $need1 + $q[1] + $ex; $need4 = $need2 + $q[2] + $q[3] + 2 * $ex
    $lq = if ($Prof["QEMU_RSS_SRC"] -eq "measured") { "đo thật $($Prof['QEMU_RSS_AT'])" } else { "ƯỚC LƯỢNG" }
    $lb = if ($Prof["UBUNTU_BASE_SRC"] -eq "measured") { "đo thật" } else { "ƯỚC LƯỢNG" }
    Say "  RAM Ubuntu cần khoảng: 1 máy IoT $need1 MB, 2 máy $need2 MB, 4 máy $need4 MB (QEMU: $lq; Ubuntu + worker: $lb; lúc chạy mẫu có thể cao hơn)."
    Say "  Ngưỡng: Ubuntu ≥ 8 GB → 4 máy; 6–8 GB → tối đa 2; < 6 GB → 1; và không quá số vCPU − $(PI 'CPU_RESERVE') (chừa cho Ubuntu + realtime)."
    if ($vcpus -gt 0) { $allowed = [Math]::Min($allowed, [Math]::Max(1, $vcpus - (PI "CPU_RESERVE"))) }
    if ($allowed -lt 4) { Warn "Đề nghị chạy tối đa $allowed máy IoT cùng lúc." } else { Ok "đủ RAM và CPU cho 4 máy IoT cùng lúc" }
    if ($vcpus -gt 0 -and $vcpus -lt (PI "VCPU_MIN")) { Warn "Máy ảo chỉ có $vcpus vCPU (cần ≥ $(PI 'VCPU_MIN')): máy IoT chạy chậm, số đo lệch dataset. Tăng ở VM Settings → Processors." }
    if ($vmmem -gt 0 -and ($vmmem + (PI "WINDOWS_RESERVE")) -gt $mem) { Warn "Máy ảo $vmmem MB + Windows ~$(PI 'WINDOWS_RESERVE') MB > RAM laptop $mem MB: sẽ dùng swap." }
    if ($script:MaxParallel -gt $allowed) {
        Bad "lab.conf MAX_PARALLEL=$($script:MaxParallel) lớn hơn mức đề nghị $allowed"
        if (Fix "ghi MAX_PARALLEL=$allowed vào lab.conf (lab run sẽ tôn trọng)" @("SetConf MAX_PARALLEL $allowed")) { $script:Fails-- }
    } elseif ($script:MaxParallel -lt $allowed) {
        # máy ảo vừa nâng cấu hình: trước đây chỉ hạ, không bao giờ nâng lại (vd kẹt ở 1 sau khi lên 4 vCPU / 8 GB)
        Warn "lab.conf MAX_PARALLEL=$($script:MaxParallel) thấp hơn mức máy chạy được ($allowed)"
        if (Fix "ghi MAX_PARALLEL=$allowed vào lab.conf" @("SetConf MAX_PARALLEL $allowed")) { $script:MaxParallel = $allowed }
    }
    $drive = if ($script:VmxPath) { (Split-Path -Qualifier $script:VmxPath).TrimEnd(':') } else { $env:SystemDrive.TrimEnd(':') }
    $free = [int]((Get-PSDrive $drive).Free / 1MB)
    if ($free -ge 20000) { Ok "ổ ${drive}: trống $free MB" } else { Warn "ổ ${drive}: chỉ trống $free MB (máy ảo Ubuntu nên có ≥ 20 GB)" }

    Step "Thư mục mẫu trên laptop"
    New-Item -ItemType Directory -Force -Path $script:SamplesDir -ErrorAction SilentlyContinue | Out-Null
    if (InRepo $script:SamplesDir) { Bad "SAMPLES_DIR=$($script:SamplesDir) nằm trong repo: mẫu dễ bị git add nhầm. Đổi SAMPLES_DIR trong lab.conf ra ngoài repo." }
    elseif (Test-Path $script:SamplesDir) { Ok "SAMPLES_DIR=$($script:SamplesDir) (bỏ .zip mẫu vào đây rồi: .\lab.ps1 push)" }
    else { Bad "Không tạo được SAMPLES_DIR=$($script:SamplesDir)" }
    Info "  Giữ mẫu ở dạng .zip có mật khẩu và không giải nén trên Windows; Ubuntu tự giải nén khi xếp hàng."

    Step "Ảo hoá phần cứng và Hyper-V"
    $hv = [bool]$cs.HypervisorPresent
    if ($hv) { Ok "VT-x/AMD-V đang bật (Windows đang chạy hypervisor nên không đọc trực tiếp được)" }
    elseif (($cpu | Where-Object { $_.VirtualizationFirmwareEnabled }).Count -gt 0) { Ok "VT-x/AMD-V đang bật" }
    else { Bad "VT-x/AMD-V chưa bật. Không tự sửa được: vào BIOS/UEFI (phím F2/Del/F10 lúc khởi động, hoặc Settings → Recovery → Advanced startup → UEFI) → bật 'Intel Virtualization Technology' / 'SVM Mode'." }
    $feats = @()
    # Get-WindowsOptionalFeature cần quyền admin; không có thì dựa vào HypervisorPresent và trạng thái VBS
    foreach ($f in @("Microsoft-Hyper-V-All", "VirtualMachinePlatform", "HypervisorPlatform", "Containers-DisposableClientVM")) {
        try { $st = Get-WindowsOptionalFeature -Online -FeatureName $f -ErrorAction Stop; if ($st.State -eq "Enabled") { $feats += $f } } catch { }
    }
    $vbs = 0
    try { $vbs = (Get-CimInstance -Namespace root\Microsoft\Windows\DeviceGuard -ClassName Win32_DeviceGuard -ErrorAction Stop).VirtualizationBasedSecurityStatus } catch { }
    $hvlt = ""
    try { $hvlt = ((bcdedit /enum "{current}" 2>$null) | Select-String "hypervisorlaunchtype").ToString() } catch { }
    if ($feats.Count -eq 0 -and $vbs -ne 2 -and -not $hv) { Ok "Hyper-V / VBS tắt: VMware chạy thẳng trên VT-x" }
    else {
        $why = @($feats)
        if ($vbs -eq 2) { $why += "VBS đang chạy" }
        if ($hv) { $why += "hypervisor có mặt" }
        # LƯU Ý, không HỎNG: VMware 17 chạy được trên Hyper-V (Windows Hypervisor Platform), chỉ chậm hơn; cài / chạy mẫu không
        # phụ thuộc bước này. Tắt là việc tuỳ chọn, có điều kiện (HyperVOff)
        Warn ("Hyper-V/VBS đang bật (" + ($why -join ", ") + "): VMware vẫn chạy trên Hyper-V nhưng chậm hơn, số đo hiệu năng có thể lệch. KHÔNG bắt buộc tắt.")
        if ($hvlt) { Info "  bcdedit hiện tại: $hvlt" }
        HyperVOff $vbs
    }

    Step "Phần mềm ảo hoá"
    switch ($script:Mode) {
        "vmware" { Ok "VMware có vmrun ($($script:Vmrun)): chế độ đầy đủ, lab start/stop tự bật/tắt máy" }
        "ssh" {
            if ($script:Virt -eq "ssh") { Warn "VIRT=ssh trong lab.conf: chế độ chỉ SSH, tự bật máy Ubuntu bằng tay rồi dùng lab" }
            else { Warn "Chỉ có VMware Player (không vmrun): chế độ chỉ SSH, tự bật máy Ubuntu bằng tay rồi dùng lab" }
        }
        "virtualbox" { Ok "VirtualBox ($($script:VBoxM)): lab start/stop dùng VBoxManage" }
        "none" { Bad "Không có VMware/VirtualBox. Tải VMware Workstation Pro (miễn phí cho cá nhân từ 11/2024, cần tài khoản Broadcom): https://www.vmware.com/products/desktop-hypervisor/workstation-and-fusion" }
    }
    if ($script:Mode -eq "vmware") {
        if ($script:VmxPath -and (Test-Path $script:VmxPath)) { Ok "VMX_PATH: $($script:VmxPath)" } else { AutoVm | Out-Null }
    }
    if ($script:Mode -eq "virtualbox") {
        if ($script:VboxName -and (@(& $script:VBoxM list vms) -match [regex]::Escape("`"$($script:VboxName)`"")).Count -gt 0) { Ok "VirtualBox VM: $($script:VboxName)" }
        else { AutoVm | Out-Null }
    }

    Step "Mạng Host-only"
    if ($script:Mode -eq "vmware" -or $script:Mode -eq "ssh") {
        $ad = Get-NetAdapter -IncludeHidden -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "*VMnet1" -or $_.InterfaceDescription -like "*VMnet1*" }
        if ($ad) { Ok "card Host-only VMnet1: $((Get-NetIPAddress -InterfaceIndex $ad[0].ifIndex -AddressFamily IPv4 -ErrorAction SilentlyContinue).IPAddress)" }
        else {
            Bad "Không có card Host-only VMnet1"
            if ($script:Vnetlib) {
                $vl = $script:Vnetlib
                $cmds = @("& '$vl' -- add adapter vmnet1", "& '$vl' -- set vnet vmnet1 addr 192.168.56.0", "& '$vl' -- set vnet vmnet1 mask 255.255.255.0", "& '$vl' -- update adapter vmnet1", "& '$vl' -- update dhcp vmnet1")
                if (Fix "thử tạo VMnet1 Host-only 192.168.56.0/24 bằng vnetlib (không chắc chạy trên mọi bản VMware)" $cmds -Admin) {
                    if (Get-NetAdapter -IncludeHidden | Where-Object { $_.Name -like "*VMnet1" }) { Ok "đã có VMnet1"; $script:Fails-- }
                }
            }
            Info "    Làm tay: VMware → Edit → Virtual Network Editor → Change Settings → Add Network → VMnet1 → Host-only, Subnet 192.168.56.0. Rồi VM Settings → Network Adapter → Custom: VMnet1."
        }
    } elseif ($script:Mode -eq "virtualbox") {
        $ifs = & $script:VBoxM list hostonlyifs 2>$null | Select-String "^Name:"
        if ($ifs) { Ok "VirtualBox Host-only: $(($ifs | ForEach-Object { $_.ToString().Substring(5).Trim() }) -join ', ')" }
        else {
            Bad "VirtualBox chưa có card Host-only"
            $vb = $script:VBoxM
            if (Fix "tạo card Host-only" @("& '$vb' hostonlyif create") -Admin) { $script:Fails-- }
        }
    }
    if ($script:VmIp) {
        $pre = ($script:VmIp -replace '\.\d+$', '.')
        $same = { param($p) Get-NetIPAddress -AddressFamily IPv4 -ErrorAction SilentlyContinue | Where-Object { $_.IPAddress.StartsWith($p) } }
        # VM_IP cũ / mặc định không cùng mạng: dò lại IP thật của Ubuntu trước khi báo
        if (-not (& $same $pre) -and -not (SshOk)) { FindIp | Out-Null; $pre = ($script:VmIp -replace '\.\d+$', '.') }
        if (& $same $pre) { Ok "laptop có IP cùng mạng với Ubuntu ($($script:VmIp))" }
        else { Warn "laptop không có IP nào cùng mạng ${pre}0/24 với VM_IP=$($script:VmIp), và không dò được Ubuntu: máy Ubuntu đã bật? card mạng của nó là Host-only (VMnet1)?" }
    } else { Info "lab.conf chưa có VM_IP: lab tự dò khi Ubuntu bật" }

    Step "SSH"
    if ((Get-Command ssh -ErrorAction SilentlyContinue) -and (Get-Command scp -ErrorAction SilentlyContinue)) { Ok "có ssh/scp (OpenSSH Client)" }
    else {
        Bad "Thiếu OpenSSH Client của Windows"
        if (Fix "bật OpenSSH Client" @("Add-WindowsCapability -Online -Name OpenSSH.Client~~~~0.0.1.0 | Out-Null") -Admin) { $script:Fails--; Warn "Mở cửa sổ PowerShell mới để có lệnh ssh." }
    }
    if ((SshOk) -or (FindIp)) { Ok "SSH vào $(Target) được (khoá $($script:SshKey))" }
    else {
        if ($script:Mode -ne "ssh" -and -not (VmRunning)) {
            Bad "Máy Ubuntu chưa bật / chưa tới được"
            if (($script:Mode -eq "vmware" -or $script:Mode -eq "virtualbox") -and (AskYN "    Bật máy Ubuntu?" "y")) { try { StartVm } catch { Warn "$_" } }
        }
        if (-not (SshOk)) {
            $port = $false
            try { $t = New-Object Net.Sockets.TcpClient; $port = $t.ConnectAsync($script:VmIp, 22).Wait(4000); $t.Close() } catch { }
            $a = (SshArgs) + @("-o", "BatchMode=yes", (Target), "true")
            $hk = (& ssh @a 2>&1 | Out-String)
            if ($hk -match "HOST IDENTIFICATION HAS CHANGED") {
                Bad "Host key của Ubuntu ở $($script:VmIp) đã đổi so với lần trước laptop lưu (thường do vừa cài lại Ubuntu / SSH server)"
                Info "    Chỉ đồng ý nếu bạn vừa cài lại máy ảo Ubuntu này; nếu không thì dừng lại hỏi nhóm (có thể là máy khác trùng IP)."
                if (Fix "xoá host key cũ của $($script:VmIp) trong known_hosts của laptop" @("ssh-keygen -R '$($script:VmIp)'")) { $script:Fails-- }
            }
            if (SshOk) { Ok "SSH được" }
            elseif ($port) {
                Bad "Ubuntu mở cổng 22 nhưng SSH bằng khoá không được"
                $u = AskUser
                if ($u -ne $script:VmUser) { SetConf "VM_USER" $u; $script:VmUser = $u }
                $k = $script:SshKey
                $cmds = @()
                if (-not (Test-Path $k)) {
                    $cmds += "New-Item -ItemType Directory -Force -Path '$(Split-Path -Parent $k)' | Out-Null"
                    $cmds += "ssh-keygen -t ed25519 -N '""""' -f '$k'"
                }
                $cmds += "Get-Content '$k.pub' | ssh -o StrictHostKeyChecking=accept-new $(Target) 'mkdir -p ~/.ssh && chmod 700 ~/.ssh && cat >> ~/.ssh/authorized_keys && chmod 600 ~/.ssh/authorized_keys'"
                if (Fix "tạo khoá (nếu chưa có) và chép lên Ubuntu (hỏi mật khẩu Ubuntu 1 lần)" $cmds) { if (SshOk) { Ok "SSH được"; $script:Fails-- } }
            } else {
                Bad "Không tới được $($script:VmIp):22. Kiểm: Ubuntu đã bật? card mạng của máy ảo là Host-only? sandbox_env.sh đã đặt IP $($script:VmIp)? (cửa sổ VMware: ip -br a)"
            }
        }
    }
    if (SshOk) {
        Step "Kiểm trong Ubuntu (sandbox check)"
        if (-not (SbxInstalled)) { InstallSandbox | Out-Null }
        elseif (-not (SbxCheck)) { $script:Fails++ }
    }

    Step "Kết quả"
    if ($script:Fails -le 0) { Write-Host "  lab doctor: đạt" -ForegroundColor Green } else { Write-Host "  lab doctor: $($script:Fails) mục còn hỏng (nhật ký $LogPath)" -ForegroundColor Red }
}

# ---------------------------------------------------------------- lệnh
# StartVm: bật máy Ubuntu (nếu tắt) và chờ SSH được. CmdStart: thêm đồng bộ code + bật worker máy IoT
function StartVm {
    LoadConf; DetectVirt
    if ((SshOk) -or (FindIp)) { Say "Ubuntu đang chạy ($($script:VmIp))." }
    else {
        if (-not (AutoVm)) { Die "Chạy: .\lab.ps1 doctor" }
        switch ($script:Mode) {
            "vmware" { if (-not (VmRunning)) { Say "PS> vmrun -T ws start `"$($script:VmxPath)`" nogui"; & $script:Vmrun -T ws start $script:VmxPath nogui } }
            "virtualbox" { if (-not (VmRunning)) { Say "PS> VBoxManage startvm `"$($script:VboxName)`" --type headless"; & $script:VBoxM startvm $script:VboxName --type headless } }
            "ssh" { Say "Chế độ chỉ SSH: hãy bật máy Ubuntu trong VMware Player."; Read-Host "Bật xong thì Enter" | Out-Null }
            default { Die "Không có VMware/VirtualBox. Chạy: .\lab.ps1 doctor" }
        }
        Say "Chờ SSH vào Ubuntu (tối đa 3 phút; IP tự dò nếu khác $($script:VmIp))..."
        $end = (Get-Date).AddMinutes(3); $next = (Get-Date).AddSeconds(20)
        while (-not (SshOk)) {
            if ((Get-Date) -gt $end) { Die "Không SSH được sau 3 phút (card Host-only của Ubuntu có IP chưa?). Chạy: .\lab.ps1 doctor" }
            if ((Get-Date) -gt $next) {
                if (FindIp) { break }
                if ((PortOpen @($script:VmIp)).Count -gt 0) { Die "Ubuntu đã bật ở $($script:VmIp) nhưng laptop chưa có khoá SSH vào đó: lab doctor (mục 1) chép khoá, cần mật khẩu Ubuntu 1 lần" }
                $next = (Get-Date).AddSeconds(15)
            }
            Start-Sleep 3
        }
    }
}
function CmdStart {
    StartVm
    NatCard off
    SyncCode | Out-Null
    if ((Rsh "sandbox start") -ne 0) { Die "sandbox start lỗi (Ubuntu đã cài sandbox chưa? mục 1)" }
}
# Ensure: màn 1 của e2e, chỉ làm đúng chỗ còn thiếu và chỉ in chỗ hỏng ($script:Quiet): bật máy ảo + SSH (không được thì
# doctor), chưa cài sandbox thì InstallSandbox, cài rồi thì sandbox check -q. Mọi câu hỏi y/N do người dùng bấm
function Ensure {
    $script:Quiet = $true
    try {
        try { StartVm } catch { Warn "$_" }
        if (-not (SshOk)) { Warn "Chưa SSH được vào Ubuntu: sửa phần SSH"; Doctor; if (-not (SshOk)) { Die "Vẫn chưa SSH được vào Ubuntu" } }
        if (-not (SbxInstalled)) { if (-not (InstallSandbox)) { Die "Chưa cài xong sandbox" }; return }
        SyncCode | Out-Null                     # check chạy đúng bản code của laptop
        if (-not (SbxCheck)) { Die "sandbox check còn mục hỏng (xem trên)" }
    } finally { $script:Quiet = $false }
    Ok "máy ảo, SSH, sandbox: sẵn sàng"
}
function CmdStop {
    LoadConf; DetectVirt
    if (SshOk) {
        if ((Rsh "sandbox stop") -ne 0) {
            if (-not $Force) { Warn "Còn mẫu đang chạy; chưa tắt máy. Huỷ mẫu và tắt: .\lab.ps1 stop -Force"; return }
            Rsh "sandbox stop --force" | Out-Null
        }
    }
    # VmPowerOff chờ máy tắt hẳn (tối đa 2 phút, quá thì hỏi tắt cứng) rồi báo: trước chỉ gửi lệnh tắt, không báo gì
    # nên trông như kẹt
    if ($script:Mode -in "vmware", "virtualbox") {
        if (VmPowerOff) { Ok "Đã tắt máy Ubuntu. Bật lại: .\lab.ps1 (menu mục 2 hoặc 8)" } else { Warn "Máy Ubuntu chưa tắt" }
    } elseif (AskYN "Tắt máy Ubuntu (sudo poweroff)?" "n") { Rsh "sudo poweroff" | Out-Null; Ok "Đã gửi lệnh tắt máy Ubuntu" }
}
function NeedSsh {
    LoadConf
    if (-not (SshOk)) { DetectVirt; if (-not (FindIp)) { Die "Không SSH được vào Ubuntu. Chạy: .\lab.ps1 start hoặc .\lab.ps1 doctor" } }
    SyncCode | Out-Null
}
$RepoDir = (Resolve-Path (Join-Path $HostDir "..\..")).Path
function InRepo([string]$d) {
    if (-not (Test-Path $d)) { return $false }
    $full = (Resolve-Path $d).Path.TrimEnd('\', '/') + [IO.Path]::DirectorySeparatorChar
    return $full.StartsWith($RepoDir.TrimEnd('\', '/') + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)
}
# Đường dẫn trong Ubuntu (thư mục dữ liệu đổi được lúc cài): var | inbox
function RemotePath([string]$what) {
    $a = (SshArgs) + @("-o", "BatchMode=yes", (Target), "sandbox path $what")
    $r = @(& ssh @a 2>$null) | Where-Object { $_ } | Select-Object -Last 1
    if (-not $r) { Die "Không hỏi được đường dẫn '$what' trong Ubuntu (lệnh sandbox đã cài chưa? sandbox_env.sh)" }
    return $r.Trim()
}
function CmdPush([string]$src) {
    NeedSsh
    $move = $false
    if (-not $src) { $src = $script:SamplesDir; $move = $true; New-Item -ItemType Directory -Force -Path $src | Out-Null }
    if (Test-Path $src -PathType Container) {
        $files = @(Get-ChildItem -Path $src -File | Where-Object { -not $_.Name.StartsWith(".") })
        if ($files.Count -eq 0) { Say "Không có file nào trong $src. Bỏ mẫu (.zip có mật khẩu) vào đó rồi chạy lại."; return }
    } elseif (Test-Path $src -PathType Leaf) { $files = @(Get-Item $src) }
    else { Die "Không có file/thư mục: $src" }
    if (InRepo $files[0].DirectoryName) { Warn "Mẫu đang nằm trong repo ($RepoDir): dễ bị git add nhầm. Nên chuyển ra ngoài (SAMPLES_DIR trong lab.conf)." }
    $inbox = RemotePath "inbox"
    $n = 0
    foreach ($f in $files) {
        $name = $f.Name -replace '[^A-Za-z0-9._-]', '_'
        if ($name -notmatch '\.(zip|7z)$') { Warn "$name không phải .zip/.7z: nên nén mẫu kèm mật khẩu; không giải nén mẫu trên Windows (Ubuntu tự giải nén)." }
        # Chép vào tên tạm .<tên>.part rồi mới đổi tên: sandbox queue bỏ qua file ẩn nên không xếp hàng file đang chép dở
        Say "PS> scp `"$($f.FullName)`" $(Target):$inbox/.$name.part; ssh $(Target) mv .$name.part $name"
        $a = (SshArgs) + @("-q", $f.FullName, "$(Target):$inbox/.$name.part")
        & scp @a
        if ($LASTEXITCODE -ne 0) { Bad "chép $($f.Name) lỗi"; continue }
        $a = (SshArgs) + @((Target), "mv -f -- '$inbox/.$name.part' '$inbox/$name'")
        & ssh @a
        if ($LASTEXITCODE -ne 0) { Bad "đổi tên $name trong Ubuntu lỗi"; continue }
        if ($move) {
            $sent = Join-Path $script:SamplesDir "sent"
            New-Item -ItemType Directory -Force -Path $sent | Out-Null
            Move-Item -Force -Path $f.FullName -Destination $sent
        }
        $n++
    }
    $tail = if ($move) { ", bản trên laptop chuyển vào $(Join-Path $script:SamplesDir 'sent')" } else { "" }
    Say "Đã chép $n file vào $inbox$tail. Xếp hàng + chạy: .\lab.ps1 run"
}
# push [link] [--limit N]: Ubuntu tự lấy hết zip mới trong thư mục Google Drive (rclone) vào inbox, không qua laptop.
# Link: tham số > GDRIVE_FOLDER trong lab.conf > GDRIVE_FOLDER trong .env của repo (download_samples.py dùng).
# Không có link nào thì gửi mẫu trong SAMPLES_DIR của laptop như trước.
function CmdPushDrive([string[]]$xs) {
    NeedSsh
    NatCard on
    try { PushDrive $xs } finally { NatCard off }
}
function PushDrive([string[]]$xs) {
    $link = ""; $rest = @($xs)
    if ($rest.Count -gt 0 -and -not $rest[0].StartsWith("--")) { $link = $rest[0]; $rest = @($rest | Select-Object -Skip 1) }
    if (-not $link) { $link = (ReadKV $ConfPath)["GDRIVE_FOLDER"] }
    $envPath = Join-Path $RepoDir ".env"
    if (-not $link -and (Test-Path $envPath)) { $link = (ReadKV $envPath)["GDRIVE_FOLDER"] }
    if (-not $link) {
        Info "Chưa có link thư mục Drive (GDRIVE_FOLDER trong lab.conf / .env): gửi mẫu trong $($script:SamplesDir)"
        CmdPush ""; return
    }
    # chỉ gửi id thư mục qua SSH (link thường kèm ?usp=sharing mà SafeArgs không nhận)
    if ($link -match '/folders/([A-Za-z0-9_-]+)' -or $link -match '[?&]id=([A-Za-z0-9_-]+)') { $link = $Matches[1] }
    $a = (SshArgs) + @("-o", "BatchMode=yes", (Target), "command -v rclone")
    & ssh @a 2>$null | Out-Null
    if ($LASTEXITCODE -ne 0) {
        if (-not (AskYN "Ubuntu chưa có rclone. Cài bằng apt (sudo apt-get install -y rclone)?" "y")) { Die "Cần rclone trong Ubuntu." }
        if ((Rsh "sudo apt-get install -y rclone") -ne 0) { Die "Cài rclone trong Ubuntu lỗi." }
    }
    $a = (SshArgs) + @("-o", "BatchMode=yes", (Target), "rclone listremotes")
    $remotes = @(& ssh @a 2>$null) | ForEach-Object { $_.Trim() }
    if ($remotes -notcontains "gdrive:") {
        # rclone của laptop: PATH, hoặc bản winget vừa cài (cửa sổ cũ chưa có PATH mới); không có thì đọc thẳng file
        # cấu hình mặc định %APPDATA%\rclone\rclone.conf
        $rc = FindExe @("rclone") @(Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\Rclone.Rclone_*\*\rclone.exe" -ErrorAction SilentlyContinue | Select-Object -First 1 | ForEach-Object { $_.FullName })
        $cf = ""
        if ($rc) { $cf = (@(& $rc config file 2>$null) | Where-Object { $_ -match 'rclone\.conf' } | Select-Object -Last 1) }
        if (-not $cf) { $cf = Join-Path $env:APPDATA "rclone\rclone.conf" }
        $cf = "$cf".Trim()
        # chỉ lấy mục [gdrive] (không ghi đè rclone.conf của Ubuntu: có thể có remote khác)
        $sec = @(); $on = $false
        if (Test-Path $cf) { foreach ($l in Get-Content $cf) { if ($l -match '^\[') { $on = ($l.Trim() -eq "[gdrive]") }; if ($on) { $sec += $l } } }
        if ($sec.Count -eq 0) { Die "Ubuntu chưa có remote gdrive của rclone, laptop cũng chưa có ($cf). Trên laptop: rclone config (tạo remote kiểu drive tên gdrive) rồi chạy lại." }
        if (-not (AskYN "Ubuntu chưa có remote gdrive. Chép mục [gdrive] trong cấu hình rclone của laptop ($cf, có token Google Drive) sang Ubuntu?" "y")) { Die "Không có remote gdrive trong Ubuntu." }
        $tmp = Join-Path $env:TEMP "lab_gdrive.conf"
        [IO.File]::WriteAllText($tmp, "`n" + (($sec | ForEach-Object { $_.TrimEnd("`r") }) -join "`n") + "`n", (New-Object Text.UTF8Encoding $false))
        $a = (SshArgs) + @("-q", $tmp, "$(Target):/tmp/lab_gdrive.conf"); & scp @a
        $ok = $LASTEXITCODE -eq 0
        Remove-Item $tmp -ErrorAction SilentlyContinue
        if ($ok) {
            $a = (SshArgs) + @("-o", "BatchMode=yes", (Target), "mkdir -p ~/.config/rclone && chmod 700 ~/.config/rclone && cat /tmp/lab_gdrive.conf >> ~/.config/rclone/rclone.conf && chmod 600 ~/.config/rclone/rclone.conf; rm -f /tmp/lab_gdrive.conf")
            & ssh @a; $ok = $LASTEXITCODE -eq 0
        }
        if (-not $ok) { Die "Chép cấu hình rclone lỗi." }
        $a = (SshArgs) + @("-o", "BatchMode=yes", (Target), "rclone listremotes")
        if ((@(& ssh @a 2>$null) | ForEach-Object { $_.Trim() }) -notcontains "gdrive:") { Die "Đã chép nhưng Ubuntu vẫn không thấy remote gdrive (rclone trong Ubuntu quá cũ? rclone version)" }
        Ok "Đã chép remote gdrive của rclone sang Ubuntu"
    }
    if ((Sb ("drive " + (SafeArgs (@($link) + $rest)))) -ne 0) { Die "kéo mẫu từ Drive lỗi / bị ngắt (xem dòng trên); chạy lại thì tải tiếp phần còn thiếu" }
}
function CmdPull {
    NeedSsh
    $var = RemotePath "var"
    $dst = Join-Path $script:PullDir (Get-Date -Format "yyyyMMdd_HHmmss")
    New-Item -ItemType Directory -Force -Path $dst | Out-Null
    # network.pcap chứa cả lượt máy IoT tải mẫu về qua HTTP (như CIC) → -NoPcap nếu không muốn có bản mẫu trong pcap
    $ex = if ($NoPcap) { "--exclude='*.pcap' " } else { "" }
    # Gói thành 1 file trong Ubuntu rồi scp về: không đưa dữ liệu nhị phân qua ống dẫn của PowerShell 5.1 (làm hỏng byte)
    # convert trước (log → bảng cửa sổ features/) để 1 lần kéo có đủ bảng của lượt vừa chạy; lỗi thì vẫn kéo log thô
    if ((Rsh "sandbox convert --all") -ne 0) { Warn "sandbox convert lỗi: vẫn kéo log thô, chạy lại convert sau" }
    $remote = "/tmp/sandbox_pull_$(Get-Date -Format 'yyyyMMddHHmmss').tar.gz"
    $tarFile = Join-Path $dst "pull.tar.gz"
    Say "PS> ssh $(Target) `"tar -C '$var' -czf $remote ${ex}features runs logs`"; scp $(Target):$remote .; tar -xzf pull.tar.gz"
    $a = (SshArgs) + @((Target), "tar -C '$var' -czf $remote ${ex}features runs logs")
    & ssh @a
    if ($LASTEXITCODE -ne 0) { Die "tar trong Ubuntu lỗi" }
    $a = (SshArgs) + @("$(Target):$remote", $tarFile)
    & scp @a
    $rc = $LASTEXITCODE
    $a = (SshArgs) + @((Target), "rm -f $remote")
    & ssh @a
    if ($rc -ne 0) { Die "scp lỗi" }
    # tar của Windows (System32): mở lab từ Git Bash thì "tar" là GNU tar, hiểu D:\... là máy xa → lỗi mà trước không báo
    $tarExe = Join-Path $env:SystemRoot "System32\tar.exe"
    if (-not (Test-Path $tarExe)) { $tarExe = "tar" }
    & $tarExe -xzf $tarFile -C $dst
    if ($LASTEXITCODE -ne 0) { Die "Giải nén lỗi; file nén vẫn giữ ở $tarFile" }
    Remove-Item $tarFile
    Say "Đã chép về $dst (không có samples/, data/). Muốn lên git: chép phần cần vào outputs\results\sandbox\ rồi commit."
}
# ---------------------------------------------------------------- lệnh chạy trong Ubuntu (qua SSH)
function SafeArgs([string[]]$xs) {
    foreach ($x in $xs) { if ($x -and $x -notmatch '^[A-Za-z0-9=_.:/@-]+$') { Die "Tham số lạ: $x" } }
    return (($xs | Where-Object { $_ }) -join " ")
}
# Sb: có màn hình (bảng, console, sudo). Sbq: không màn hình, trả về các dòng output (đọc cài đặt trong Ubuntu)
function Sb([string]$cmd) { NeedSsh; return (Rsh "sandbox $cmd") }
function Sbq([string]$cmd) {
    NeedSsh
    $a = (SshArgs) + @("-o", "BatchMode=yes", (Target), "sandbox $cmd")
    $out = @(& ssh @a 2>$null)
    if ($LASTEXITCODE -ne 0) { return $null }
    return @($out | ForEach-Object { "$_".TrimEnd("`r") })
}

# ---------------------------------------------------------------- hỏi bằng số
function Title([string]$t) { Write-Host ""; Write-Host "━━━ $t ━━━" -ForegroundColor White }
# Choose: hỏi chọn 1 trong danh sách → số thứ tự. Có bàn phím thật: Pick (↑/↓, phím số); -Yes / bị chuyển hướng: gõ số
function Choose([string]$q, [int]$def, [string[]]$opts) { return (Pick $q $opts $def) }
function ChooseNum([string]$q, [int]$def, [string[]]$opts) {
    Write-Host ""; Write-Host "  $q" -ForegroundColor White
    for ($i = 0; $i -lt $opts.Count; $i++) { Write-Host ("    {0}  " -f ($i + 1)) -ForegroundColor Green -NoNewline; Write-Host $opts[$i] }
    if ($Yes) { Write-Host "  → $def (mặc định)"; return $def }
    while ($true) {
        $a = Read-Host "  Chọn [$def]"
        if ([string]::IsNullOrWhiteSpace($a)) { return $def }
        if ($a -match '^\d+$' -and [int]$a -ge 1 -and [int]$a -le $opts.Count) { Log "CHỌN $q -> $a"; return [int]$a }
    }
}
# Pick: danh sách chọn kiểu menu game: ↑/↓ di con trỏ ►, Enter chọn, phím 1–9 chọn thẳng; $hints: dòng giải thích của
# mục đang trỏ (vẽ dưới danh sách); -Esc: Esc / phím 0 → trả 0 (thoát). -Yes / không có bàn phím thật: gõ số (ChooseNum)
function Pick([string]$q, [string[]]$opts, [int]$def = 1, [string[]]$hints = @(), [switch]$Esc) {
    $interactive = $false; try { $interactive = -not [Console]::IsInputRedirected -and [Console]::WindowWidth -gt 0 } catch { }
    if ($Yes -or -not $interactive) { return (ChooseNum $q $def $opts) }
    $i = [Math]::Max(0, [Math]::Min($opts.Count - 1, $def - 1)); $w = [Math]::Max(20, [Console]::WindowWidth - 1)
    Write-Host ""; Write-Host "  $q" -ForegroundColor White
    Write-Host ("  ↑/↓ hoặc phím số · Enter chọn" + $(if ($Esc) { " · Esc thoát" } else { "" })) -ForegroundColor DarkGray
    $top = -1; $rows = $opts.Count + $(if ($hints.Count) { 2 } else { 0 })
    while ($true) {
        if ($top -ge 0) { [Console]::SetCursorPosition(0, $top) }
        for ($k = 0; $k -lt $opts.Count; $k++) {
            $sel = $k -eq $i
            $line = $(if ($sel) { "  ► " } else { "    " }) + $opts[$k]
            if ($line.Length -gt $w) { $line = $line.Substring(0, $w) }
            if ($sel) { Write-Host $line.PadRight($w) -ForegroundColor Black -BackgroundColor Cyan }
            else { Write-Host $line.PadRight($w) -ForegroundColor Gray }
        }
        if ($hints.Count) {
            $h = "  » " + $(if ($i -lt $hints.Count) { $hints[$i] } else { "" })
            if ($h.Length -gt $w) { $h = $h.Substring(0, $w) }
            Write-Host "".PadRight($w); Write-Host $h.PadRight($w) -ForegroundColor DarkYellow
        }
        if ($top -lt 0) { $top = [Console]::CursorTop - $rows }   # sau lần vẽ đầu (màn hình có thể đã cuộn)
        $key = [Console]::ReadKey($true)
        if ($key.KeyChar -match '^[1-9]$' -and [int]"$($key.KeyChar)" -le $opts.Count) { $i = [int]"$($key.KeyChar)" - 1; Log "CHỌN $q -> $($opts[$i])"; return ($i + 1) }
        if ($Esc -and ($key.Key -eq "Escape" -or $key.KeyChar -eq '0')) { return 0 }
        switch ($key.Key) {
            "UpArrow" { $i = ($i - 1 + $opts.Count) % $opts.Count }
            "DownArrow" { $i = ($i + 1) % $opts.Count }
            "Enter" { Log "CHỌN $q -> $($opts[$i])"; return ($i + 1) }
        }
    }
}
function AskStr([string]$q, [string]$def, [string]$re = "") {
    if ($Yes) { return $def }
    while ($true) {
        $p = if ($def) { "  $q [$def]" } else { "  $q" }
        $a = Read-Host $p
        if ([string]::IsNullOrWhiteSpace($a)) { $a = $def }
        if (-not $re -or $a -match $re) { return $a }
        Write-Host "  Không hợp lệ, gõ lại."
    }
}

# ---------------------------------------------------------------- chạy: hỏi lần lượt
# AskPlan: hỏi chạy gì / chip / mạng / realtime → @{ what = run|split|selftest; args; desc }. DoRun: chạy, trả mã thoát
# run = lành tính tự build + mẫu thật chung 1 lượt (--with-benign); split = lành tính trước, xong làm sạch rồi mẫu thật
function AskPlan([string]$what) {
    LoadConf
    $names = @("ARM", "MIPS", "MIPSEL", "x86"); $args2 = @()
    if ($what -ne "selftest") {
        $w = Choose "Bước 1/4 · Chạy gì?" 1 @("Lành tính tự build + mẫu thật trong hàng đợi, chạy chung 1 lượt",
            "Tách riêng: lành tính trước, có kết quả thì làm sạch máy (dừng / bật lại worker) rồi chạy mẫu thật",
            "Chạy thử lành tính (busybox của image, để kiểm môi trường)")
        $what = @("run", "split", "selftest")[$w - 1]
        if ($w -eq 1) { $args2 += "--with-benign" }
    }
    $first = if ($what -ne "selftest") { "Cả 4 chip (lần lượt từng chip, như CIC)" } else { "Cả 4 chip (cùng lúc)" }
    $c = Choose "Bước 2/4 · Chip nào?" 1 (@($first) + $names)
    if ($c -eq 1) { $chipsTxt = "cả 4 chip" } else { $args2 += $Chips[$c - 2]; $chipsTxt = $names[$c - 2] }
    $limTxt = ""
    if ($what -ne "selftest") {
        $l = Choose "Bước 3/4 · Bao nhiêu mẫu?" 1 @("Thử nhanh: 5 lành tính + 5 mẫu thật mỗi chip (~1 giờ cả 4 chip)", "10 + 10 mỗi chip (~2 giờ cả 4 chip)", "20 + 20 mỗi chip (~4 giờ cả 4 chip)", "Hết (lành tính ~290/chip + cả hàng đợi mẫu thật: nhiều ngày)")
        $lim = @(5, 10, 20, 0)[$l - 1]
        if ($lim) { $args2 += @("--limit", "$lim"); $limTxt = " · $lim + $lim mẫu/chip" }
    }
    # Mạng: luôn INetSim (Quang chốt 25/10). CIC cho máy IoT ra Internet; cô lập làm pcap ít hơn dataset 2–10 lần.
    # Muốn cô lập thì gọi thẳng sandbox run (không --inetsim)
    $args2 += "--inetsim"; $netTxt = "mạng giả INetSim"
    # realtime ghi live/events.jsonl trong Ubuntu (+ luồng NDJSON tới RT_EDGE nếu đặt trong sandbox.conf)
    $rt = Choose "Bước 4/4 · Theo dõi realtime?" 1 @("Không",
        "Có, bằng forwarder có sẵn trong máy IoT (busybox tail | nc): trễ thấp, thêm 4 tiến trình + lưu lượng TCP; kết quả để riêng",
        "Có, đọc RAM máy IoT từ ngoài (trễ < 1 s, không đổi gì trong máy)")
    $rtTxt = "không"
    if ($rt -eq 2) { $args2 += @("--realtime", "agent"); $rtTxt = "forwarder trong máy" }
    elseif ($rt -eq 3) { $args2 += "--realtime"; $rtTxt = "đọc RAM" }
    $kindTxt = @{ run = "lành tính + mẫu thật chung 1 lượt"; split = "lành tính rồi mẫu thật (tách riêng)"; selftest = "chạy thử lành tính (busybox)" }[$what]
    $desc = "$kindTxt · $chipsTxt$limTxt · $netTxt · realtime $rtTxt"
    Write-Host ""; Write-Host "  Sẽ chạy: " -ForegroundColor White -NoNewline; Write-Host $desc
    return @{ what = $what; args = $args2; desc = $desc }
}
# EnsureBenign: Ubuntu chưa build lành tính (benign/build.sh) thì hỏi rồi build; lần đầu tải toolchain OpenWrt nên cắm NAT tạm
function EnsureBenign {
    if (RemoteOk 'test -s $(sandbox path var)/benign/build/manifest.tsv') { return $true }
    Warn "Ubuntu chưa build chương trình lành tính (benign/build.sh)"
    NatCard on
    try { return (Fix "tải toolchain OpenWrt 4 chip (lần đầu, vài trăm MB) rồi build mọi nguồn benign/src trong Ubuntu" @("BuildBenign")) }
    finally { NatCard off }
}
function BuildBenign { if ((Rsh ". /etc/iot-sandbox.conf && bash `$SBX_REPO/emu/sandbox/benign/build.sh") -ne 0) { Die "build lành tính lỗi (xem dòng trên)" } }
function DoRun($p) {
    if ($p.what -ne "selftest" -and -not (EnsureBenign)) { Warn "Chưa có bản lành tính: không chạy"; return 1 }
    NatCard off
    if ($p.what -eq "selftest") { return @(Sb ("selftest " + (SafeArgs $p.args)))[-1] }
    $run = "run --max-parallel $($script:MaxParallel) "
    if ($p.what -eq "run") { return @(Sb ($run + (SafeArgs $p.args)))[-1] }
    Step "Lượt 1/2 · lành tính tự build"
    $r1 = @(Sb ($run + (SafeArgs (@("--benign") + $p.args))))[-1]
    Step "Làm sạch: dừng rồi bật lại worker máy IoT"
    if ((Sb "stop") -ne 0 -or (Sb "start") -ne 0) { Warn "Làm sạch lỗi: không chạy mẫu thật"; return 1 }
    Step "Lượt 2/2 · mẫu thật trong hàng đợi"
    $r2 = @(Sb ($run + (SafeArgs $p.args)))[-1]
    if ($r1 -ne 0) { return $r1 }
    return $r2
}
function WizRun([string]$what) {
    Title "Chạy"
    $p = AskPlan $what
    if (AskYN "  Bắt đầu?" "y") { DoRun $p | Out-Null }
}
# ---------------------------------------------------------------- e2e: các màn nối nhau, hỏng màn nào thì hỏi
# StageHead: dòng đầu màn kiểu game: MÀN 3/6 [■■■□□□] tên
function StageHead([int]$i, [int]$n, [string]$t) {
    Write-Host ""
    Write-Host ("  ╓─ MÀN $i/$n  [" + ("■" * $i) + ("□" * ($n - $i)) + "]  ") -ForegroundColor Cyan -NoNewline; Write-Host $t -ForegroundColor White
    Log "==== MÀN $i/$n $t"
}
# Score: bảng kết quả cuối lượt: mỗi màn ĐẠT / HỎNG / BỎ + thời gian
function Score($rows) {
    $w = 58
    Write-Host ""; Write-Host ("  ╔" + ("═" * $w) + "╗") -ForegroundColor Cyan
    Write-Host "  ║" -ForegroundColor Cyan -NoNewline; Write-Host " KẾT QUẢ LƯỢT CHẠY".PadRight($w) -ForegroundColor White -NoNewline; Write-Host "║" -ForegroundColor Cyan
    Write-Host ("  ╟" + ("─" * $w) + "╢") -ForegroundColor Cyan
    foreach ($r in $rows) {
        $col = switch ($r.st) { "ĐẠT" { "Green" } "HỎNG" { "Red" } default { "DarkGray" } }
        $tag = "[$($r.st)]".PadRight(7); $txt = " $($r.t)"; $sec = "$($r.s) s".PadLeft(7)
        $room = $w - 1 - $tag.Length - $sec.Length
        if ($txt.Length -gt $room) { $txt = $txt.Substring(0, $room) }
        Write-Host "  ║ " -ForegroundColor Cyan -NoNewline; Write-Host $tag -ForegroundColor $col -NoNewline
        Write-Host ($txt.PadRight($room) + $sec) -NoNewline; Write-Host "║" -ForegroundColor Cyan
        Log "KẾT QUẢ [$($r.st)] $($r.t) $($r.s) s"
    }
    Write-Host ("  ╚" + ("═" * $w) + "╝") -ForegroundColor Cyan
}
# Board (lệnh nội bộ `board`): pane phải, mỗi bước 1 màn riêng. Pane trái ghi bước đang làm vào $BoardFile (SetBoard),
# bảng đọc lại mỗi 1,5 s rồi vẽ đè tại chỗ (không xoá màn hình nên không nháy). Dữ liệu lấy qua SSH, chỉ đọc. Ubuntu chưa
# SSH được (đang bật / cài / đổi IP) thì hiện chờ rồi tự nối lại. Đóng pane để tắt.
# ponytail: 1 file chung cho mọi phiên lab trên máy; 2 phiên cùng lúc thì bảng theo phiên đổi bước sau cùng
$BoardFile = Join-Path $env:TEMP "lab_board.txt"
# SetBoard màn [mô tả]: màn = home | prepare | plan | push | start | run | pull (VIEWS trong lab_board.py); mô tả hiện dưới tên màn
function SetBoard([string]$m, [string]$detail = "") { try { [IO.File]::WriteAllText($BoardFile, "$m`n$detail", (New-Object Text.UTF8Encoding $false)) } catch { } }
function BoardOf([string]$c) {
    switch ($c) {
        { $_ -in "doctor", "check", "hyperv-restore", "install", "prepare" } { return "prepare" }
        "push" { return "push" } { $_ -in "pull", "convert" } { return "pull" } { $_ -in "start", "stop" } { return "start" }
        "live" { return "live" }
        { $_ -in "run", "selftest" } { return "plan" } default { return "run" }
    }
}
# Board: pane phải = lab_board.py (Python + rich: vẽ không nháy, hoạt ảnh, mỗi bước 1 màn). Bản tự vẽ bằng PowerShell 5.1 đã
# bỏ: biến không phân biệt hoa thường, `if` biểu thức mở mảng... vỡ liên tục.
function Board {
    $py = BoardPython
    if (-not $py) { Die "Bảng theo dõi cần Python có rich (mở lại .\lab.ps1: sẽ hỏi cài)" }
    & $py (Join-Path $HostDir "lab_board.py")
}
# BoardPython: lệnh python có rich (để chạy lab_board.py), không có thì $null
function BoardPython {
    foreach ($c in @("python", "py")) {
        if (Get-Command $c -ErrorAction SilentlyContinue) { & $c -c "import rich" 2>$null; if ($LASTEXITCODE -eq 0) { return $c } }
    }
    return $null
}
# WtProfiles: 2 profile Windows Terminal (fragment) để mỗi bên có cỡ chữ riêng: FONT_STEPS / FONT_BOARD trong lab.conf
# (mặc định 12 / 10, số lạ thì dùng mặc định). Chỉ áp cho cửa sổ Windows Terminal MỚI; Windows Terminal đang mở sẵn có thể
# chưa đọc fragment mới (dùng profile mặc định). Đang chạy: Ctrl + lăn chuột để đổi cỡ chữ từng bên
$WtSteps = "IoT Lab - Cac buoc"; $WtBoard = "IoT Lab - Bang"
function WtProfiles {
    $c = ReadKV $ConfPath; $fs = 12; $fb = 10
    if ("$($c['FONT_STEPS'])" -match '^\d{1,2}$') { $fs = [int]$c["FONT_STEPS"] }
    if ("$($c['FONT_BOARD'])" -match '^\d{1,2}$') { $fb = [int]$c["FONT_BOARD"] }
    $d = Join-Path $env:LOCALAPPDATA "Microsoft\Windows Terminal\Fragments\IoTLab"
    New-Item -ItemType Directory -Force -Path $d | Out-Null
    $j = @{ profiles = @(@{ name = $WtSteps; commandline = "powershell.exe"; hidden = $true; font = @{ size = $fs } },
                         @{ name = $WtBoard; commandline = "powershell.exe"; hidden = $true; font = @{ size = $fb } }) } | ConvertTo-Json -Depth 4
    [IO.File]::WriteAllText((Join-Path $d "lab.json"), $j, (New-Object Text.UTF8Encoding $false))
}
# Split: cả phiên lab chạy trong Windows Terminal chia đôi: trái = lệnh / menu (mọi bước), phải = Board. Đang trong
# Windows Terminal thì tách pane ngay cửa sổ này (true: chạy tiếp ở đây); cửa sổ PowerShell thường thì mở cửa sổ Windows
# Terminal mới chạy lại đúng lệnh này với -InPane (false: cửa sổ này xong việc). Không có wt / đã là pane: chạy không
# bảng. split-pane chuyển bàn phím sang pane mới (bảng) → move-focus left trả về bên trái, không thì câu hỏi không nhận phím.
function Split([string]$cmd) {
    if ($InPane -or $script:Split) { return $true }
    if (-not (Get-Command wt -ErrorAction SilentlyContinue)) { Warn "Không có Windows Terminal (wt): chạy không có bảng theo dõi bên cạnh (xem ở cửa sổ khác: .\lab.ps1 watch)"; return $true }
    if (-not (BoardPython)) {
        Warn "Bảng theo dõi cần Python có thư viện rich (chưa có)"
        if (-not (Get-Command python -ErrorAction SilentlyContinue)) { Warn "Không có Python: cài Python 3 (winget install Python.Python.3.12) rồi chạy lại. Tạm chạy không có bảng."; return $true }
        if (-not (Fix "cài rich cho Python của laptop (cùng bản Ubuntu dùng)" @("python -m pip install --user rich==13.9.4"))) { return $true }
        if (-not (BoardPython)) { Warn "Cài rich xong vẫn không import được: tạm chạy không có bảng"; return $true }
    }
    WtProfiles
    $me = Join-Path $HostDir "lab.ps1"
    $board = "split-pane -V --size 0.5 -p `"$WtBoard`" --title `"Bảng theo dõi`" powershell -NoProfile -ExecutionPolicy Bypass -File `"$me`" board"
    $script:Split = $true
    if ($env:WT_SESSION) { Start-Process wt -ArgumentList "-w 0 $board ; move-focus left"; return $true }
    # chạy lại đúng lệnh: tham số vị trí + các cờ đã gõ (switch), thêm -InPane
    $sw = ($script:Bound.Keys | Where-Object { $script:Bound[$_] -is [Management.Automation.SwitchParameter] -and $script:Bound[$_] } | ForEach-Object { "-$_" }) -join " "
    Start-Process wt -ArgumentList "-w new -p `"$WtSteps`" --title `"Các bước`" powershell -NoExit -NoProfile -ExecutionPolicy Bypass -File `"$me`" $cmd -InPane $sw ; $board ; move-focus left"
    Say "Đã mở cửa sổ Windows Terminal: trái chạy các bước, phải bảng theo dõi realtime (Alt+←/→ đổi bên)."
    return $false
}
# e2e: chạy hết 1 lượt, không phải điền gì. Màn 1 tự sửa / cài thứ còn thiếu (Ensure). Chọn chạy gì TRƯỚC khi gửi mẫu:
# lành tính / selftest thì không kéo mẫu từ Drive. Mỗi màn bắt lỗi: Thử lại / Sửa (Chuẩn bị) rồi thử lại / Bỏ qua / Dừng
# CmdE2e [màn bắt đầu]: e2e 3 = làm lại từ màn 3, dùng bài chạy đã chọn ở màn 2 lần trước ($PlanFile)
$PlanFile = Join-Path $env:TEMP "lab_plan.json"
function CmdE2e([int]$from = 1) {
    try { $Host.UI.RawUI.WindowTitle = "Các bước" } catch { }
    Title "Chạy hết 1 lượt"
    $script:Plan = $null
    if ($from -gt 2) {
        try { $j = Get-Content $PlanFile -Raw -Encoding UTF8 | ConvertFrom-Json; $script:Plan = @{ what = $j.what; args = @($j.args | Where-Object { $_ }); desc = $j.desc } }
        catch { Warn "Chưa có bài chạy đã chọn ($PlanFile): làm từ màn 2"; $from = 2 }
        if ($script:Plan) { Info "Làm lại từ màn $from, bài chạy lần trước: $($script:Plan.desc)" }
    }
    $stages = @(
        @{ t = "Chuẩn bị: máy ảo, SSH, cài / sửa sandbox"; b = "prepare"; s = { Ensure } },
        @{ t = "Chọn bài chạy"; b = "plan"; s = {
                $script:Plan = $null; $p = AskPlan ""
                if ($p.what -ne "selftest" -and "$(Sbq 'conf get SAMPLE_RUN_APPROVED')" -notmatch '=yes') {
                    Die "Mẫu thật chưa được phép chạy (SAMPLE_RUN_APPROVED khác yes, chỉ đổi khi GVHD đồng ý): chọn Thử lại rồi chọn selftest" }
                $script:Plan = $p
                try { [IO.File]::WriteAllText($PlanFile, ($p | ConvertTo-Json), (New-Object Text.UTF8Encoding $false)) } catch { } } },
        @{ t = "Gửi mẫu vào Ubuntu (Google Drive)"; b = "push"; s = {
                if (-not $script:Plan) { Die "chưa chọn bài chạy (màn 2)" }
                if ($script:Plan.what -eq "selftest") { $script:Skip = $true; Info "Chạy thử lành tính: không cần gửi mẫu"; return }
                CmdPushDrive @() } },
        @{ t = "Bật worker máy IoT"; b = "start"; s = { CmdStart } },
        @{ t = "Chạy"; b = "run"; s = {
                if (-not $script:Plan) { Die "chưa chọn bài chạy (màn 2)" }
                Say "  $($script:Plan.desc)"
                if ((DoRun $script:Plan) -ne 0) { Die "lượt chạy có mục hỏng / bị huỷ / chưa được phép (xem dòng trên)" } } },
        @{ t = "Lấy kết quả về laptop"; b = "pull"; s = { CmdPull } }
    )
    $rows = @(); $n = $stages.Count
    for ($k = [Math]::Max(0, [Math]::Min($from, $n) - 1); $k -lt $n; $k++) {
        $st = $stages[$k]; $tries = 0; $t0 = Get-Date
        while ($true) {
            StageHead ($k + 1) $n $st.t; SetBoard $st.b $(if ($st.b -eq "run" -and $script:Plan) { $script:Plan.desc } else { "" })
            $script:Skip = $false; $tries++
            try { & $st.s | Out-Null; $res = $(if ($script:Skip) { "BỎ" } else { "ĐẠT" }); break }
            catch {
                ShowErr $_
                # -Yes: thử sửa 1 lần rồi dừng (không lặp vô hạn khi không có người)
                $c = Choose "Màn $($k + 1) hỏng. Làm gì?" $(if ($tries -ge 2) { 4 } else { 2 }) @("Thử lại", "Sửa (chỉ hiện chỗ hỏng) rồi thử lại", "Bỏ qua, sang màn sau", "Dừng lượt chạy")
                if ($c -eq 2) { SetBoard "prepare"; $script:Quiet = $true; try { Doctor } catch { ShowErr $_ } finally { $script:Quiet = $false } }
                if ($c -eq 3) { $res = "HỎNG"; break }
                if ($c -eq 4) { $res = "HỎNG"; $k = $n; break }
            }
        }
        $rows += @{ t = $st.t; st = $res; s = [int]((Get-Date) - $t0).TotalSeconds }
    }
    Score $rows
    if (AskYN "Tắt sandbox?" "n") { CmdStop }
    SetBoard "home"
    Info "Xong lượt. Kết quả ở PULL_DIR; chạy tiếp: .\lab.ps1 (menu) hoặc .\lab.ps1 e2e"
}
function WizConsole {
    $c = Choose "Máy IoT nào?" 1 @("ARM", "MIPS", "MIPSEL", "x86", "Máy khác (gõ tên, vd arm-2)")
    $m = if ($c -eq 5) { AskStr "Tên máy" "arm-2" '^(arm|mips|mipsel|x86)(-([1-9]|10))?$' } else { $Chips[$c - 1] }
    Sb "console $m" | Out-Null
}
function WizWatch {
    Title "Theo dõi"
    switch (Choose "Xem gì?" 1 @("Bảng trạng thái các máy IoT (tự làm mới)", "Console 1 máy IoT", "Realtime các mẫu đang chạy (strace / pcap)",
            "Kết quả realtime về laptop: mô hình E9 chấm từng mẫu, báo động ngay khi có (mở TRƯỚC khi chạy mẫu)",
            "Dữ liệu realtime đổ về laptop, chưa chấm (xem luồng strace / sar / pcap tới tay)")) {
        1 { Sb "watch" | Out-Null } 2 { WizConsole } 3 { Sb "realtime --follow" | Out-Null } 4 { CmdLive $false } 5 { CmdLive $true }
    }
}
# CmdLive: kết quả realtime về laptop. Ubuntu đẩy luồng NDJSON (RT_EDGE=127.0.0.1:9900 trong sandbox.conf) qua đường hầm
# SSH ngược tới laptop; laptop chạy src/realtime/live.py: chấm bằng mô hình E9 của Tâm, hoặc -raw chỉ in dữ liệu tới tay.
# Chấm ở laptop chứ không ở Ubuntu: Ubuntu 4 vCPU đã bị máy IoT chiếm, laptop rảnh; đường hầm chỉ thêm vài ms.
# Mở trước khi chạy mẫu (lượt bắt đầu trước khi mở thì bỏ, không ghép nửa lượt). Ctrl-C để dừng, đường hầm tự đóng.
function CmdLive([bool]$raw) {
    NeedSsh
    if (-not (Get-Command python -ErrorAction SilentlyContinue)) { Die "Cần Python trên laptop (src/requirements.txt)" }
    if (-not $raw) {
        & python -c "import lightgbm, xgboost, duckdb" 2>$null
        if ($LASTEXITCODE -ne 0 -and -not (Fix "cài thư viện để nạp mô hình (bản ghim trong src/requirements.txt)" @("python -m pip install lightgbm==4.7.0 xgboost==3.4.1 duckdb==1.5.6"))) {
            Die "Thiếu lightgbm / xgboost / duckdb trên laptop"
        }
    }
    if ("$(Sbq 'conf get RT_EDGE')" -notmatch '=127\.0\.0\.1:9900') {
        Sbq "conf set RT_EDGE=127.0.0.1:9900" | Out-Null
        Info "Đặt RT_EDGE=127.0.0.1:9900 trong sandbox.conf của Ubuntu"
    }
    $a = (SshArgs) + @("-o", "BatchMode=yes", "-o", "ExitOnForwardFailure=yes", "-o", "ServerAliveInterval=15", "-N", "-R", "9900:127.0.0.1:9900", (Target))
    $tun = Start-Process ssh -ArgumentList $a -NoNewWindow -PassThru
    $env:PYTHONIOENCODING = "utf-8"
    SetBoard "live"                       # bảng phải: màn REALTIME (đọc outputs/results/realtime/live_status.json)
    try { & python (Join-Path $RepoDir "src\realtime\live.py") --listen 127.0.0.1:9900 @(if ($raw) { "--raw" }) }
    finally { if (-not $tun.HasExited) { Stop-Process -Id $tun.Id -Force -ErrorAction SilentlyContinue } }
}
function WizPrepare {
    Title "Chuẩn bị"
    Doctor
}

# ---------------------------------------------------------------- menu: cây, đi tuần tự từ trên xuống
# Banner: 1 dòng tên (logo khối to ở bảng bên phải, màn Sảnh)
function Banner { Write-Host "  ██▓ " -ForegroundColor Gray -NoNewline; Write-Host "IoT " -ForegroundColor White -NoNewline; Write-Host "SANDBOX LAB" -ForegroundColor Green -NoNewline; Write-Host "   laptop ⇄ Ubuntu qua SSH" -ForegroundColor DarkGray }
# Hud: thanh trạng thái (máy ảo / SSH / sandbox đã cài) → trả số mục menu nên chọn tiếp (con trỏ đứng sẵn ở đó)
function Hud {
    LoadConf; DetectVirt
    $vm = ($script:Mode -ne "none") -and (VmRunning)
    $ssh = $vm -and (SshOk)                 # máy tắt thì khỏi chờ SSH timeout
    $inst = $ssh -and (SbxInstalled)
    $dot = { param($on, $t) Write-Host $(if ($on) { "  ● " } else { "  ○ " }) -ForegroundColor $(if ($on) { "Green" } else { "Red" }) -NoNewline; Write-Host $t -NoNewline }
    & $dot $vm "Máy ảo"; & $dot $ssh "SSH $(Target)"; & $dot $inst "Sandbox"
    Write-Host "   song song ≤ $($script:MaxParallel)" -ForegroundColor DarkGray
    if (-not $ssh -or -not $inst) { $n = 1; $t = "chưa sẵn sàng: chọn 1 (tự bật máy, SSH, cài) hoặc 8 (làm luôn cả lượt)" }
    else { $n = 8; $t = "sẵn sàng: chọn 8 chạy hết 1 lượt, hoặc đi từng bước 2 → 7" }
    Write-Host "  » $t" -ForegroundColor DarkYellow
    return $n
}
$MenuTree = @(
    @("1", "prepare", "Chuẩn bị", "kiểm & sửa laptop, máy ảo, SSH; Ubuntu chưa có sandbox thì chép repo và cài"),
    @("2", "start", "Bật sandbox", "bật máy Ubuntu, đồng bộ code của laptop, bật worker máy IoT"),
    @("3", "push", "Gửi mẫu", "Ubuntu tự lấy hết zip mới trong thư mục Google Drive (không có link: gửi SAMPLES_DIR)"),
    @("4", "run-any", "Chạy", "lành + thật chung / tách riêng / selftest → chip → mạng → realtime"),
    @("5", "watch-any", "Theo dõi", "bảng trạng thái / console 1 máy IoT / realtime / kết quả realtime về laptop"),
    @("6", "pull", "Lấy kết quả", "features, runs, logs về laptop (PULL_DIR)"),
    @("7", "stop", "Tắt sandbox", "dừng worker rồi tắt máy Ubuntu"),
    @("8", "e2e", "Chạy hết 1 lượt", "Windows Terminal chia đôi: trái các bước (thiếu gì tự cài / sửa, hỏng thì hỏi thử lại), phải bảng realtime")
)
function ShowTree { foreach ($m in $MenuTree) { Write-Host "    $($m[0])  " -ForegroundColor Green -NoNewline; Write-Host $m[2].PadRight(18) -NoNewline; Write-Host $m[3] -ForegroundColor DarkGray } }
function Menu {
    while ($true) {
        try { Clear-Host } catch { }
        SetBoard "home"; Banner; $def = Hud
        $opts = @($MenuTree | ForEach-Object { "$($_[0])  $($_[2])" }); $hints = @($MenuTree | ForEach-Object { $_[3] })
        $c = Pick "Chọn màn" $opts $def $hints -Esc
        if ($c -le 0) { return }
        $m = $MenuTree[$c - 1]
        Write-Host ""
        try {
            switch ($m[1]) {
                "prepare" { SetBoard "prepare"; WizPrepare } "run-any" { SetBoard "plan"; WizRun "" } "watch-any" { SetBoard "run"; WizWatch }
                default { Main $m[1] "" @() }
            }
        } catch { ShowErr $_ }
        Read-Host "  (Enter để về menu)" | Out-Null
    }
}
function ShowHelp {
    Banner
    Write-Host ""; Write-Host "  .\lab.ps1 (không kèm gì): menu, đi lần lượt 1 → 7, hoặc 8 để chạy hết 1 lượt:"; Write-Host ""
    ShowTree
    Write-Host ""
    Write-Host "  Lệnh tắt (không kèm gì là hỏi như menu): " -ForegroundColor White -NoNewline
    Write-Host "e2e · doctor · start · push · run · selftest · watch · console · realtime · convert · pull · stop"
    Write-Host "  push [link] [--limit N]: Ubuntu tự lấy hết zip mới trong thư mục Google Drive (GDRIVE_FOLDER); push <file|thư mục>: chép từ laptop"
    Write-Host "  doctor -ConfirmHelloRemoved: tắt Hyper-V/VBS (tuỳ chọn) sau khi đã tự gỡ Windows Hello; hyperv-restore: đặt lại như cũ"
    Write-Host "  -Yes: tự trả lời mặc định mọi câu hỏi (chạy không có người)" -ForegroundColor DarkGray
}

function Main([string]$c, [string]$a, [string[]]$rest) {
    # cờ -Inetsim / -Realtime / -Agent / -Benign / -ChipsParallel chỉ dành cho script tự động; người dùng chọn trong câu hỏi
    $flags = @()
    if ($Inetsim) { $flags += "--inetsim" }
    if ($Realtime -or $Agent) { $flags += "--realtime" }
    if ($Agent) { $flags += "agent" }              # -Agent: forwarder trong máy IoT (như lab.sh run --realtime agent)
    if ($Benign) { $flags += "--benign" }
    if ($ChipsParallel) { $flags += "--chips-parallel" }
    $all = @(@($a) + @($rest) | Where-Object { $_ })
    # lệnh có chạy bước (hỏi / chạy lâu): bảng theo dõi realtime bên cạnh. Tham số lạ (dấu cách, ngoặc) thì không chạy lại
    if ($c -in "menu", "e2e", "doctor", "start", "push", "run", "selftest", "pull", "stop", "convert", "check", "hyperv-restore", "live") {
        $cl = (@($c) + $all | ForEach-Object { if ($_ -match '^[A-Za-z0-9=_.:/@\-]+$') { $_ } else { "'" + ($_ -replace "'", "''") + "'" } }) -join " "
        if (-not (Split $cl)) { return }
    }
    if ($c -notin "board", "help", "menu") { SetBoard (BoardOf $c) }   # bảng bên phải đổi sang màn của bước này
    switch ($c) {
        "doctor" { Doctor }
        "hyperv-restore" { HyperVRestore }
        "start" { CmdStart }
        "stop" { CmdStop }
        "status" { Sb "status" | Out-Null }
        "watch" { Sb "watch" | Out-Null }
        "queue" { Sb "queue" | Out-Null }
        "tmux" { Sb "tmux" | Out-Null }
        { $_ -in "run", "selftest" } {
            if ($all.Count -eq 0 -and $flags.Count -eq 0) { WizRun $c; break }
            if ($c -eq "run") {
                foreach ($x in $all) { if ($Chips -notcontains $x) { Die "Chip không hợp lệ: $x (arm, mips, mipsel, x86)" } }
                LoadConf; Sb ("run --max-parallel $($script:MaxParallel) " + (SafeArgs ($flags + $all))) | Out-Null
            } else { Sb ("selftest " + (SafeArgs ($flags + $all))) | Out-Null }
        }
        "console" {
            if (-not $a) { WizConsole; break }
            if ($a -notmatch '^(arm|mips|mipsel|x86)(-([1-9]|10))?$') { Die "Máy không hợp lệ: $a (vd arm, arm-2)" }
            Sb "console $a" | Out-Null
        }
        "realtime" { if ($all.Count -eq 0) { Sb "realtime --follow" | Out-Null } else { Sb ("realtime " + (SafeArgs $all)) | Out-Null } }
        "live" { CmdLive ($all -contains "raw") }
        "check" { NeedSsh; SbxCheck (SafeArgs $all) | Out-Null }
        "net" { Sb ("net " + (SafeArgs $all)) | Out-Null }
        "conf" { Sb ("conf " + (SafeArgs $all)) | Out-Null }
        "convert" { Sb ("convert " + (SafeArgs $all)) | Out-Null }
        "path" { Sb ("path " + (SafeArgs $all)) | Out-Null }
        "install" { Say "install chạy TRONG Ubuntu sandbox. Từ laptop: .\lab.ps1 doctor (mục 1) tự chép repo sang Ubuntu và cài. Hoặc trong Ubuntu: bash emu/sandbox/lab.sh install (README mục 10.4)" }
        # mặc định lấy từ Drive; kèm file/thư mục có thật trên laptop thì chép thứ đó như cũ
        "push" {
            $xs = @($all | Where-Object { $_ -ne "--drive" })
            if ($xs.Count -gt 0 -and -not $xs[0].StartsWith("--") -and (Test-Path $xs[0])) { CmdPush $xs[0] } else { CmdPushDrive $xs }
        }
        "pull" { CmdPull }
        "e2e" { CmdE2e $(if ("$a" -match '^[1-6]$') { [int]$a } else { 1 }) }
        "board" { Board }
        "menu" { Menu }
        "help" { ShowHelp }
        default { ShowHelp }
    }
}

try { Main $Command $Arg $Rest } catch { ShowErr $_; exit 1 }
