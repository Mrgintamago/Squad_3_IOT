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
    [switch]$ConfirmHelloRemoved
)
# "Continue": với "Stop", PowerShell 5.1 coi mọi dòng stderr của lệnh ngoài (ssh, vmrun) là lỗi và dừng script
$ErrorActionPreference = "Continue"
try { [Console]::OutputEncoding = [System.Text.Encoding]::UTF8 } catch { }

$HostDir = Split-Path -Parent $MyInvocation.MyCommand.Path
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
function Step([string]$m) { Write-Host ""; Write-Host "==== $m ====" -ForegroundColor White; Log "==== $m" }
function Ok([string]$m) { Write-Host "  [ĐẠT] " -ForegroundColor Green -NoNewline; Write-Host $m; Log "[ĐẠT] $m" }
function Bad([string]$m) { Write-Host "  [HỎNG] " -ForegroundColor Red -NoNewline; Write-Host $m; Log "[HỎNG] $m"; $script:Fails++ }
function Warn([string]$m) { Write-Host "  [LƯU Ý] " -ForegroundColor Yellow -NoNewline; Write-Host $m; Log "[LƯU Ý] $m" }
function Info([string]$m) { Write-Host "  $m" -ForegroundColor DarkGray; Log $m }
function Die([string]$m) { Write-Host ""; Write-Host "[LỖI] $m" -ForegroundColor Red; Log "[LỖI] $m"; exit 1 }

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
function SshOk {
    if (-not (Get-Command ssh -ErrorAction SilentlyContinue)) { return $false }
    $a = (SshArgs) + @("-o", "BatchMode=yes", (Target), "true")
    & ssh @a 2>$null | Out-Null
    return ($LASTEXITCODE -eq 0)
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
    $c = Pick "User đăng nhập Ubuntu?" (@($list) + "Gõ tên khác...") $def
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
            if ($mac) { $r += @{ mac = $mac.ToUpper().Replace(":", "-"); nat = ($kv["$n.connectionType"] -eq "nat" -or $kv["$n.vnet"] -eq "VMnet8") } }
        }
    }
    if ($script:Mode -eq "virtualbox" -and $script:VboxName) {
        $info = @(& $script:VBoxM showvminfo $script:VboxName --machinereadable 2>$null)
        foreach ($l in $info) {
            if ($l -match '^macaddress(\d+)="([0-9A-Fa-f]{12})"') {
                $i = $Matches[1]; $mac = ($Matches[2].ToUpper() -split '(..)' | Where-Object { $_ }) -join "-"
                $r += @{ mac = $mac; nat = (($info -match "^nic$i=`"nat`"").Count -gt 0) }
            }
        }
    }
    return $r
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
    # tar --unlink-first: xoá file cũ rồi mới ghi (inode mới) nên script bash / worker đang chạy dở vẫn đọc bản cũ
    if ($ok) { $a = (SshArgs) + @("-o", "BatchMode=yes", (Target), "tar --unlink-first -xf /tmp/lab_sync.tar -C '$rrepo'; r=`$?; rm -f /tmp/lab_sync.tar; exit `$r"); & ssh @a; $ok = $LASTEXITCODE -eq 0 }
    Remove-Item $tar -ErrorAction SilentlyContinue
    if ($ok) { Info "Đã đồng bộ code sandbox của laptop sang Ubuntu ($rrepo)" } else { Warn "Đồng bộ code sang Ubuntu lỗi ($rrepo ghi được không?): Ubuntu có thể đang chạy code cũ" }
}

# ---------------------------------------------------------------- doctor
function Doctor {
    $script:InDoctor = $true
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
            if (($script:Mode -eq "vmware" -or $script:Mode -eq "virtualbox") -and (AskYN "    Thử lab start?" "y")) { try { CmdStart } catch { } }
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
    if (SshOk) { Step "Kiểm trong Ubuntu (sandbox check)"; if ((Rsh "sandbox check") -ne 0) { $script:Fails++ } }

    Step "Kết quả"
    if ($script:Fails -le 0) { Write-Host "  lab doctor: đạt" -ForegroundColor Green } else { Write-Host "  lab doctor: $($script:Fails) mục còn hỏng (nhật ký $LogPath)" -ForegroundColor Red }
}

# ---------------------------------------------------------------- lệnh
# StartFail: lab start không xong. Gọi từ doctor thì quay về doctor (bước SSH ngay sau đó chép khoá) thay vì thoát:
# Die là exit, try/catch của doctor không bắt được
function StartFail([string]$m) { if ($script:InDoctor) { Warn $m; throw "start" }; Die $m }
function CmdStart {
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
            if ((Get-Date) -gt $end) { StartFail "Không SSH được sau 3 phút (card Host-only của Ubuntu có IP chưa?). Chạy: .\lab.ps1 doctor" }
            if ((Get-Date) -gt $next) {
                if (FindIp) { break }
                if ((PortOpen @($script:VmIp)).Count -gt 0) { StartFail "Ubuntu đã bật ở $($script:VmIp) nhưng laptop chưa có khoá SSH vào đó: lab doctor (mục 1) chép khoá, cần mật khẩu Ubuntu 1 lần" }
                $next = (Get-Date).AddSeconds(15)
            }
            Start-Sleep 3
        }
    }
    SyncCode | Out-Null
    Rsh "sandbox start" | Out-Null
}
function CmdStop {
    LoadConf; DetectVirt
    if (SshOk) {
        if ((Rsh "sandbox stop") -ne 0) {
            if (-not $Force) { Warn "Còn mẫu đang chạy; chưa tắt máy. Huỷ mẫu và tắt: .\lab.ps1 stop -Force"; return }
            Rsh "sandbox stop --force" | Out-Null
        }
    }
    switch ($script:Mode) {
        "vmware" { Say "PS> vmrun -T ws stop `"$($script:VmxPath)`" soft"; & $script:Vmrun -T ws stop $script:VmxPath soft }
        "virtualbox" { Say "PS> VBoxManage controlvm `"$($script:VboxName)`" acpipowerbutton"; & $script:VBoxM controlvm $script:VboxName acpipowerbutton }
        default { if (AskYN "Tắt máy Ubuntu (sudo poweroff)?" "n") { Rsh "sudo poweroff" | Out-Null } }
    }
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
    Sb ("drive " + (SafeArgs (@($link) + $rest))) | Out-Null
}
function CmdPull {
    NeedSsh
    $var = RemotePath "var"
    $dst = Join-Path $script:PullDir (Get-Date -Format "yyyyMMdd_HHmmss")
    New-Item -ItemType Directory -Force -Path $dst | Out-Null
    # network.pcap chứa cả lượt máy IoT tải mẫu về qua HTTP (như CIC) → -NoPcap nếu không muốn có bản mẫu trong pcap
    $ex = if ($NoPcap) { "--exclude='*.pcap' " } else { "" }
    # Gói thành 1 file trong Ubuntu rồi scp về: không đưa dữ liệu nhị phân qua ống dẫn của PowerShell 5.1 (làm hỏng byte)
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
    tar -xzf $tarFile -C $dst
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
function Choose([string]$q, [int]$def, [string[]]$opts) {
    Write-Host ""; Write-Host "  $q" -ForegroundColor White
    for ($i = 0; $i -lt $opts.Count; $i++) { Write-Host ("    {0}  " -f ($i + 1)) -ForegroundColor Green -NoNewline; Write-Host $opts[$i] }
    if ($Yes) { Write-Host "  → $def (mặc định)"; return $def }
    while ($true) {
        $a = Read-Host "  Chọn [$def]"
        if ([string]::IsNullOrWhiteSpace($a)) { return $def }
        if ($a -match '^\d+$' -and [int]$a -ge 1 -and [int]$a -le $opts.Count) { Log "CHỌN $q -> $a"; return [int]$a }
    }
}
# Pick: danh sách chọn bằng ↑/↓ + Enter → số thứ tự (1, 2, ...). -Yes / không có bàn phím thật: như Choose (gõ số)
function Pick([string]$q, [string[]]$opts, [int]$def = 1) {
    $interactive = $false; try { $interactive = -not [Console]::IsInputRedirected -and [Console]::WindowWidth -gt 0 } catch { }
    if ($Yes -or -not $interactive) { return (Choose $q $def $opts) }
    $i = [Math]::Max(0, [Math]::Min($opts.Count - 1, $def - 1)); $w = [Math]::Max(20, [Console]::WindowWidth - 1)
    Write-Host ""; Write-Host "  $q  (↑/↓ chọn, Enter xác nhận)" -ForegroundColor White
    $top = -1
    while ($true) {
        if ($top -ge 0) { [Console]::SetCursorPosition(0, $top) }
        for ($k = 0; $k -lt $opts.Count; $k++) {
            $line = $(if ($k -eq $i) { "  > " } else { "    " }) + $opts[$k]
            if ($line.Length -gt $w) { $line = $line.Substring(0, $w) }
            Write-Host $line.PadRight($w) -ForegroundColor $(if ($k -eq $i) { "Green" } else { "Gray" })
        }
        if ($top -lt 0) { $top = [Console]::CursorTop - $opts.Count }   # sau lần vẽ đầu (màn hình có thể đã cuộn)
        $key = [Console]::ReadKey($true)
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
function WizRun([string]$what) {
    LoadConf
    $names = @("ARM", "MIPS", "MIPSEL", "x86"); $args2 = @()
    Title "Chạy"
    if (-not $what) {
        $w = Choose "Bước 1/4 · Chạy gì?" 1 @("Mẫu trong hàng đợi (đã gửi vào Ubuntu)",
            "Chương trình lành tính tự build (benign/build.sh, đúng sha256 trong manifest)",
            "Chạy thử lành tính (busybox của image, để kiểm môi trường)")
        $what = if ($w -eq 3) { "selftest" } else { "run" }
        if ($w -eq 2) { $args2 += "--benign" }
    }
    $first = if ($what -eq "run") { "Cả 4 chip (lần lượt từng chip, như CIC)" } else { "Cả 4 chip (cùng lúc)" }
    $c = Choose "Bước 2/4 · Chip nào?" 1 (@($first) + $names)
    if ($c -eq 1) { $chipsTxt = "cả 4 chip" } else { $args2 += $Chips[$c - 2]; $chipsTxt = $names[$c - 2] }
    $n = Choose "Bước 3/4 · Mạng cho máy IoT?" 1 @("Cô lập: máy IoT gửi gói ra nhưng không ai trả lời (mặc định)",
        "Mạng giả INetSim: có trả lời DNS/HTTP/IRC giả (kết quả để riêng, không trộn với cô lập)")
    if ($n -eq 2) { $args2 += "--inetsim"; $netTxt = "mạng giả INetSim" } else { $netTxt = "cô lập" }
    # realtime ghi live/events.jsonl trong Ubuntu (+ luồng NDJSON tới RT_EDGE nếu đặt trong sandbox.conf)
    $rt = Choose "Bước 4/4 · Theo dõi realtime?" 1 @("Không",
        "Có, bằng forwarder có sẵn trong máy IoT (busybox tail | nc): trễ thấp, thêm 4 tiến trình + lưu lượng TCP; kết quả để riêng",
        "Có, đọc RAM máy IoT từ ngoài (trễ < 1 s, không đổi gì trong máy)")
    $rtTxt = "không"
    if ($rt -eq 2) { $args2 += @("--realtime", "agent"); $rtTxt = "forwarder trong máy" }
    elseif ($rt -eq 3) { $args2 += "--realtime"; $rtTxt = "đọc RAM" }
    $kindTxt = if ($what -eq "selftest") { "chạy thử lành tính (busybox)" } elseif ($args2 -contains "--benign") { "lành tính tự build" } else { "mẫu trong hàng đợi" }
    Write-Host ""; Write-Host "  Sẽ chạy: " -ForegroundColor White -NoNewline; Write-Host "$kindTxt · $chipsTxt · $netTxt · realtime $rtTxt"
    if (-not (AskYN "  Bắt đầu?" "y")) { return }
    if ($what -eq "run") { Sb ("run --max-parallel $($script:MaxParallel) " + (SafeArgs $args2)) | Out-Null }
    else { Sb ("selftest " + (SafeArgs $args2)) | Out-Null }
}
# e2e: chạy hết 1 lượt, không phải điền gì: bật Ubuntu (tự tìm máy ảo, IP, đồng bộ code) → lấy hết mẫu mới trong thư
# mục Drive → chạy (hỏi chip, mạng, realtime như mục 4) → kéo kết quả về laptop → hỏi tắt
function CmdE2e {
    Title "Chạy hết 1 lượt"
    CmdStart
    CmdPushDrive @()
    WizRun "run"
    CmdPull
    if (AskYN "Tắt sandbox?" "n") { CmdStop }
}
function WizConsole {
    $c = Choose "Máy IoT nào?" 1 @("ARM", "MIPS", "MIPSEL", "x86", "Máy khác (gõ tên, vd arm-2)")
    $m = if ($c -eq 5) { AskStr "Tên máy" "arm-2" '^(arm|mips|mipsel|x86)(-([1-9]|10))?$' } else { $Chips[$c - 1] }
    Sb "console $m" | Out-Null
}
function WizWatch {
    Title "Theo dõi"
    switch (Choose "Xem gì?" 1 @("Bảng trạng thái các máy IoT (tự làm mới)", "Console 1 máy IoT", "Realtime các mẫu đang chạy (strace / pcap)")) {
        1 { Sb "watch" | Out-Null } 2 { WizConsole } 3 { Sb "realtime --follow" | Out-Null }
    }
}
function WizPrepare {
    Title "Chuẩn bị"
    Doctor
}

# ---------------------------------------------------------------- menu: cây, đi tuần tự từ trên xuống
function Banner {
    $where = if (Test-Path $ConfPath) { $c = ReadKV $ConfPath; "laptop → $($c['VM_USER'])@$($c['VM_IP']) qua SSH" } else { "laptop, chưa có lab.conf (bước 1 sẽ tạo)" }
    Write-Host "━━━ IoT sandbox ━━━  " -ForegroundColor White -NoNewline; Write-Host $where
}
$MenuTree = @(
    @("1", "prepare", "Chuẩn bị (kiểm & sửa môi trường)", @()),
    @("2", "start", "Bật sandbox", @()),
    @("3", "push", "Gửi mẫu vào Ubuntu (lấy hết từ thư mục Google Drive)", @()),
    @("4", "run-any", "Chạy", @("Mẫu trong hàng đợi / lành tính tự build / chạy thử", "rồi hỏi: chip → mạng → realtime")),
    @("5", "watch-any", "Theo dõi", @("Bảng trạng thái", "Console 1 máy IoT", "Realtime")),
    @("6", "pull", "Lấy kết quả về laptop", @()),
    @("7", "stop", "Tắt sandbox", @()),
    @("8", "e2e", "Chạy hết 1 lượt (2 → 3 → 4 → 6, tự tìm máy ảo, IP, đồng bộ code)", @())
)
function ShowTree {
    foreach ($m in $MenuTree) {
        Write-Host "    $($m[0])  " -ForegroundColor Green -NoNewline; Write-Host $m[2]
        $subs = @($m[3])
        for ($k = 0; $k -lt $subs.Count; $k++) {
            $i = if ($k -eq $subs.Count - 1) { "└─" } else { "├─" }
            Write-Host "       $i $($subs[$k])" -ForegroundColor DarkGray
        }
    }
}
function Menu {
    while ($true) {
        Write-Host ""; Banner; ShowTree
        Write-Host "    0  " -ForegroundColor Green -NoNewline; Write-Host "Thoát"
        $x = Read-Host "Chọn"
        if (-not $x -or $x -eq "0") { return }
        $m = $MenuTree | Where-Object { $_[0] -eq $x } | Select-Object -First 1
        if (-not $m) { continue }
        try {
            switch ($m[1]) {
                "prepare" { WizPrepare } "run-any" { WizRun "" } "watch-any" { WizWatch }
                default { Main $m[1] "" @() }
            }
        } catch { Write-Host $_ -ForegroundColor Red }
        Read-Host "  (Enter để về menu)" | Out-Null
    }
}
function ShowHelp {
    Banner
    Write-Host ""; Write-Host "  Chạy .\lab.ps1 (không kèm gì) để mở menu, đi lần lượt từ 1 tới 7, hoặc 8 để chạy hết 1 lượt:"; Write-Host ""
    ShowTree
    Write-Host ""
    Write-Host "  Lệnh tắt (không kèm gì là hỏi như menu): " -ForegroundColor White -NoNewline
    Write-Host "e2e · doctor · start · push · run · selftest · watch · console · realtime · convert · pull · stop"
    Write-Host "  push [link] [--limit N]: Ubuntu tự lấy hết zip mới trong thư mục Google Drive (GDRIVE_FOLDER); push <file|thư mục>: chép từ laptop"
    Write-Host "  doctor -ConfirmHelloRemoved: tắt Hyper-V/VBS (tuỳ chọn) sau khi đã tự gỡ Windows Hello; hyperv-restore: đặt lại như cũ"
    Write-Host "  Cài lần đầu: trong Ubuntu chạy bash emu/sandbox/lab.sh install." -ForegroundColor DarkGray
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
        "check" { Sb ("check " + (SafeArgs $all)) | Out-Null }
        "net" { Sb ("net " + (SafeArgs $all)) | Out-Null }
        "conf" { Sb ("conf " + (SafeArgs $all)) | Out-Null }
        "convert" { Sb ("convert " + (SafeArgs $all)) | Out-Null }
        "path" { Sb ("path " + (SafeArgs $all)) | Out-Null }
        "install" { Say "install chạy TRONG Ubuntu sandbox: mở cửa sổ VMware (hoặc ssh vào), clone repo rồi chạy: bash emu/sandbox/lab.sh install (README mục 10.4)" }
        # mặc định lấy từ Drive; kèm file/thư mục có thật trên laptop thì chép thứ đó như cũ
        "push" {
            $xs = @($all | Where-Object { $_ -ne "--drive" })
            if ($xs.Count -gt 0 -and -not $xs[0].StartsWith("--") -and (Test-Path $xs[0])) { CmdPush $xs[0] } else { CmdPushDrive $xs }
        }
        "pull" { CmdPull }
        "e2e" { CmdE2e }
        "menu" { Menu }
        "help" { ShowHelp }
        default { ShowHelp }
    }
}

Main $Command $Arg $Rest
