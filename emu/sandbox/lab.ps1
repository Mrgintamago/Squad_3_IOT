<#
lab.ps1 — LỆNH DUY NHẤT của sandbox trên Windows (bản Linux: lab.sh, cùng bộ lệnh). Laptop Windows điều khiển máy
ảo Ubuntu sandbox qua SSH (mạng Host-only); mọi việc trong Ubuntu lab.ps1 gửi qua SSH, không cần gọi file nào khác.
Chạy được trên Windows PowerShell 5.1.

  .\lab.ps1                 menu
  .\lab.ps1 help            đủ lệnh, theo nhóm
  .\lab.ps1 <lệnh> [tham số] [-Inetsim] [-Realtime] [-Follow] [-Test] [-NoPcap] [-Force] [-Yes]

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
    [switch]$Follow,
    [switch]$Test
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

function Log([string]$m) { try { Add-Content -Path $LogPath -Value ("{0} {1}" -f (Get-Date -Format "yyyy-MM-dd HH:mm:ss"), $m) -Encoding UTF8 } catch { } }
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
        $script = ($cmds -join "; ") + "; Write-Host 'Xong. Đóng cửa sổ này.'; Start-Sleep 3"
        $enc = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($script))
        $p = Start-Process powershell -Verb RunAs -Wait -PassThru -ArgumentList @("-NoProfile", "-ExecutionPolicy", "Bypass", "-EncodedCommand", $enc)
        return ($p.ExitCode -eq 0)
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
    $script:MaxParallel = 4; if ($c["MAX_PARALLEL"]) { $script:MaxParallel = [int]$c["MAX_PARALLEL"] }
    if (-not $script:SshKey) { $script:SshKey = Join-Path $env:USERPROFILE ".ssh\id_ed25519" }
    if (-not $script:Virt) { $script:Virt = "auto" }
    $pd = $c["PULL_DIR"]; if (-not $pd) { $pd = "sandbox_pull" }
    if (-not [IO.Path]::IsPathRooted($pd)) { $pd = Join-Path $HostDir $pd }
    $script:PullDir = $pd
    $home2 = if ($env:USERPROFILE) { $env:USERPROFILE } else { $HOME }
    $sd = $c["SAMPLES_DIR"]; if (-not $sd) { $sd = Join-Path $home2 "sandbox_samples" }
    if ($sd.StartsWith("~")) { $sd = $home2 + $sd.Substring(1) }
    $script:SamplesDir = $sd
    $script:SiemVmx = $c["SIEM_VMX_PATH"]; $script:SiemVbox = $c["SIEM_VBOX_NAME"]; $script:SiemIp = $c["SIEM_IP"]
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
        "vmware" { return ((& $script:Vmrun list 2>$null) -match [regex]::Escape($script:VmxPath)).Count -gt 0 }
        "virtualbox" { return ((& $script:VBoxM list runningvms 2>$null) -match [regex]::Escape("`"$($script:VboxName)`"")).Count -gt 0 }
        default { return (SshOk) }
    }
}
function VmxGet([string]$k) {
    if (-not $script:VmxPath -or -not (Test-Path $script:VmxPath)) { return $null }
    foreach ($l in Get-Content $script:VmxPath) { if ($l -match "^$([regex]::Escape($k))\s*=\s*`"(.*)`"") { $v = $Matches[1] } }
    return $v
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
    $vmmem = 0; $vcpus = 0
    $m = VmxGet "memsize"; if ($m) { $vmmem = [int]$m }
    $v = VmxGet "numvcpus"; if ($v) { $vcpus = [int]$v } elseif ($script:VmxPath) { $vcpus = 1 }
    if ($vmmem -gt 0) { Say "  Máy ảo Ubuntu ($($script:VmxPath)): $vmmem MB RAM, $vcpus vCPU" }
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
    Say "  Ngưỡng: Ubuntu ≥ 8 GB → 4 máy; 6–8 GB → tối đa 2; < 6 GB → 1."
    if ($allowed -lt 4) { Warn "Đề nghị chạy tối đa $allowed máy IoT cùng lúc." } else { Ok "đủ RAM cho 4 máy IoT cùng lúc" }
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
        Bad ("Hyper-V/VBS đang bật (" + ($why -join ", ") + "): VMware phải chạy trên Hyper-V, chậm hơn và lệch hiệu năng")
        Warn "Tắt Hyper-V thì WSL2, Docker Desktop, Windows Sandbox NGỪNG chạy cho tới khi bật lại; Memory integrity (Core isolation) cũng tắt. Cần khởi động lại."
        $cmds = @("bcdedit /set hypervisorlaunchtype off")
        # Không có quyền admin thì không đọc được danh sách tính năng: tắt cả 4 (tính năng đã tắt / không có thì bỏ qua)
        foreach ($f in @("Microsoft-Hyper-V-All", "VirtualMachinePlatform", "HypervisorPlatform", "Containers-DisposableClientVM")) {
            $cmds += "Disable-WindowsOptionalFeature -Online -FeatureName $f -NoRestart -ErrorAction SilentlyContinue | Out-Null"
        }
        $cmds += "reg add HKLM\SYSTEM\CurrentControlSet\Control\DeviceGuard /v EnableVirtualizationBasedSecurity /t REG_DWORD /d 0 /f"
        $cmds += "reg add HKLM\SYSTEM\CurrentControlSet\Control\DeviceGuard\Scenarios\HypervisorEnforcedCodeIntegrity /v Enabled /t REG_DWORD /d 0 /f"
        if (Fix "tắt Hyper-V, nền tảng máy ảo và VBS (cần khởi động lại)" $cmds -Admin) {
            Warn "Đã tắt. KHỞI ĐỘNG LẠI Windows rồi chạy lại: .\lab.ps1 doctor. Nếu VBS vẫn chạy (Credential Guard bật bằng UEFI lock/Group Policy) thì phải tắt theo hướng dẫn của Microsoft cho Credential Guard."
            $script:Fails--
        }
        if ($hvlt) { Info "  bcdedit hiện tại: $hvlt" }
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
        if (-not $script:VmxPath -or -not (Test-Path $script:VmxPath)) {
            Bad "lab.conf chưa có VMX_PATH đúng (file .vmx của máy Ubuntu)"
            $docs = Join-Path ([Environment]::GetFolderPath("MyDocuments")) "Virtual Machines"
            if (Test-Path $docs) { Get-ChildItem -Path $docs -Filter *.vmx -Recurse -ErrorAction SilentlyContinue | Select-Object -First 5 | ForEach-Object { Info "    Tìm thấy: $($_.FullName)" } }
        } else { Ok "VMX_PATH: $($script:VmxPath)" }
    }
    if ($script:Mode -eq "virtualbox") {
        if ($script:VboxName -and ((& $script:VBoxM list vms) -match [regex]::Escape("`"$($script:VboxName)`"")).Count -gt 0) { Ok "VirtualBox VM: $($script:VboxName)" }
        else { Bad "lab.conf VBOX_NAME chưa đúng. Có: $((& $script:VBoxM list vms) -join ' ')" }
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
        if (Get-NetIPAddress -AddressFamily IPv4 -ErrorAction SilentlyContinue | Where-Object { $_.IPAddress.StartsWith($pre) }) { Ok "laptop có IP cùng mạng với Ubuntu ($($script:VmIp))" }
        else { Warn "laptop không có IP nào cùng mạng ${pre}0/24 với VM_IP=$($script:VmIp): kiểm lại card Host-only và VM_IP trong lab.conf" }
    } else { Bad "lab.conf chưa có VM_IP (IP cố định của Ubuntu, sandbox_env.sh in ra ở cuối)" }

    Step "SSH"
    if ((Get-Command ssh -ErrorAction SilentlyContinue) -and (Get-Command scp -ErrorAction SilentlyContinue)) { Ok "có ssh/scp (OpenSSH Client)" }
    else {
        Bad "Thiếu OpenSSH Client của Windows"
        if (Fix "bật OpenSSH Client" @("Add-WindowsCapability -Online -Name OpenSSH.Client~~~~0.0.1.0 | Out-Null") -Admin) { $script:Fails--; Warn "Mở cửa sổ PowerShell mới để có lệnh ssh." }
    }
    if (SshOk) { Ok "SSH vào $(Target) được (khoá $($script:SshKey))" }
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
function CmdStart {
    LoadConf; DetectVirt
    if ($script:SiemVmx -or $script:SiemVbox) { SiemCmd "start" }
    if (SshOk) { Say "Ubuntu đang chạy." }
    else {
        switch ($script:Mode) {
            "vmware" {
                if (-not $script:VmxPath -or -not (Test-Path $script:VmxPath)) { Die "lab.conf: VMX_PATH chưa đúng. Chạy: .\lab.ps1 doctor" }
                Say "PS> vmrun -T ws start `"$($script:VmxPath)`" nogui"; & $script:Vmrun -T ws start $script:VmxPath nogui
            }
            "virtualbox" { Say "PS> VBoxManage startvm `"$($script:VboxName)`" --type headless"; & $script:VBoxM startvm $script:VboxName --type headless }
            "ssh" { Say "Chế độ chỉ SSH: hãy bật máy Ubuntu trong VMware Player."; Read-Host "Bật xong thì Enter" | Out-Null }
            default { Die "Không có VMware/VirtualBox. Chạy: .\lab.ps1 doctor" }
        }
        Say "Chờ SSH $(Target) (tối đa 3 phút)..."
        $end = (Get-Date).AddMinutes(3)
        while (-not (SshOk)) { if ((Get-Date) -gt $end) { Die "Không SSH được sau 3 phút. Chạy: .\lab.ps1 doctor" }; Start-Sleep 3 }
    }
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
function NeedSsh { LoadConf; if (-not (SshOk)) { Die "Không SSH được vào $(Target). Chạy: .\lab.ps1 start hoặc .\lab.ps1 doctor" } }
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
# ---------------------------------------------------------------- VM Wazuh/Splunk (máy nhận realtime, headless)
function SiemRunning {
    switch ($script:Mode) {
        "vmware" { if (-not $script:SiemVmx) { return $false }; return ((& $script:Vmrun list 2>$null) -match [regex]::Escape($script:SiemVmx)).Count -gt 0 }
        "virtualbox" { if (-not $script:SiemVbox) { return $false }; return ((& $script:VBoxM list runningvms 2>$null) -match [regex]::Escape("`"$($script:SiemVbox)`"")).Count -gt 0 }
        default { return $false }
    }
}
function SiemCmd([string]$what) {
    LoadConf; DetectVirt
    if (-not $what) { $what = "status" }
    switch ($what) {
        "start" {
            if (SiemRunning) { Say "VM SIEM đang chạy."; return }
            switch ($script:Mode) {
                "vmware" {
                    if (-not $script:SiemVmx -or -not (Test-Path $script:SiemVmx)) { Die "lab.conf: SIEM_VMX_PATH chưa đúng (file .vmx của VM Wazuh/Splunk)" }
                    Say "PS> vmrun -T ws start `"$($script:SiemVmx)`" nogui"; & $script:Vmrun -T ws start $script:SiemVmx nogui
                }
                "virtualbox" { Say "PS> VBoxManage startvm `"$($script:SiemVbox)`" --type headless"; & $script:VBoxM startvm $script:SiemVbox --type headless }
                default { Warn "Chế độ $($script:Mode): tự bật VM SIEM bằng tay." }
            }
        }
        "stop" {
            switch ($script:Mode) {
                "vmware" { Say "PS> vmrun -T ws stop `"$($script:SiemVmx)`" soft"; & $script:Vmrun -T ws stop $script:SiemVmx soft }
                "virtualbox" { Say "PS> VBoxManage controlvm `"$($script:SiemVbox)`" acpipowerbutton"; & $script:VBoxM controlvm $script:SiemVbox acpipowerbutton }
                default { Warn "Chế độ $($script:Mode): tự tắt VM SIEM bằng tay." }
            }
        }
        "status" {
            if (SiemRunning) { Ok "VM SIEM đang chạy" } else { Info "VM SIEM: không thấy chạy (hoặc chưa khai báo SIEM_VMX_PATH / SIEM_VBOX_NAME)" }
            if ($script:SiemIp) {
                foreach ($port in @(514, 1514, 8088, 443, 5601, 8000)) {
                    $t = New-Object Net.Sockets.TcpClient
                    try { if ($t.ConnectAsync($script:SiemIp, $port).Wait(1500)) { Ok "$($script:SiemIp):$port mở (từ laptop)" } } catch { } finally { $t.Close() }
                }
            }
            if (SshOk) { Rsh "sandbox realtime --test" | Out-Null }
        }
        default { Die "Cách dùng: .\lab.ps1 siem start|stop|status" }
    }
}

# ---------------------------------------------------------------- lệnh chạy trong Ubuntu (qua SSH)
function SafeArgs([string[]]$xs) {
    foreach ($x in $xs) { if ($x -and $x -notmatch '^[A-Za-z0-9=_.:/-]+$') { Die "Tham số lạ: $x" } }
    return (($xs | Where-Object { $_ }) -join " ")
}
function Sb([string]$cmd) { NeedSsh; return (Rsh "sandbox $cmd") }

# ---------------------------------------------------------------- giao diện
$Help = @(
    @("Máy ảo", "doctor", "kiểm laptop + máy ảo, mục nào hỏng thì hỏi y/N có sửa"),
    @("Máy ảo", "start / stop [-Force]", "bật / tắt Ubuntu (và VM SIEM nếu khai báo) + worker"),
    @("Máy ảo", "siem start|stop|status", "VM Wazuh/Splunk riêng (headless): bật, tắt, kiểm cổng + gửi sự kiện thử"),
    @("Mẫu", "push [file|thư mục]", "chép mẫu (.zip có mật khẩu) vào Ubuntu; không kèm gì: mọi file trong SAMPLES_DIR"),
    @("Mẫu", "run [chip] [-Inetsim] [-Realtime]", "chạy hàng đợi theo đợt từng chip (cô lập; -Inetsim: mạng giả)"),
    @("Mẫu", "selftest [máy...] [-Inetsim] [-Realtime]", "chạy 1 chương trình lành tính / chip, kiểm đủ 4 log"),
    @("Mẫu", "queue", "xếp mẫu trong inbox vào hàng đợi (run tự gọi)"),
    @("Mẫu", "pull [-NoPcap]", "chép kết quả + log về laptop (không chép mẫu)"),
    @("Theo dõi", "status / watch", "bảng trạng thái các máy IoT (1 lần / tự làm mới)"),
    @("Theo dõi", "console <chip|máy>", "xem console máy IoT (arm: máy đang chạy của chip; arm-2: đúng máy đó)"),
    @("Theo dõi", "tmux", "1 ô bảng trạng thái + 4 ô console"),
    @("Realtime", "realtime [chip|máy] [-Follow]", "đọc strace/sar/pcap lúc mẫu đang chạy, gửi Wazuh/Splunk"),
    @("Realtime", "realtime -Test", "gửi 1 sự kiện thử tới Wazuh/Splunk (RT_SYSLOG / RT_HEC_URL trong sandbox.conf)"),
    @("Cài & kiểm", "install", "cài môi trường: chạy TRONG Ubuntu (bash emu/sandbox/lab.sh install)"),
    @("Cài & kiểm", "check [--boot-test [--all]]", "kiểm lại môi trường Ubuntu, hỏi sửa; --boot-test: bật thử máy IoT"),
    @("Cài & kiểm", "net up|down|verify|probe|status [máy...]", "mạng riêng mỗi máy IoT + luật cô lập")
)
function Banner {
    $where = if (Test-Path $ConfPath) { $c = ReadKV $ConfPath; "laptop → $($c['VM_USER'])@$($c['VM_IP']) qua SSH" } else { "laptop, chưa có lab.conf (lab doctor tạo)" }
    Write-Host "━━━ IoT sandbox ━━━  " -ForegroundColor White -NoNewline; Write-Host $where
}
function ShowHelp {
    Banner
    $g = ""
    foreach ($h in $Help) {
        if ($h[0] -ne $g) { Write-Host ""; Write-Host "  $($h[0])" -ForegroundColor White; $g = $h[0] }
        Write-Host ("    " + ("lab " + $h[1]).PadRight(46)) -ForegroundColor Green -NoNewline; Write-Host " $($h[2])"
    }
    Write-Host ""
    Write-Host "  Máy IoT: arm, mips, mipsel, x86 (máy 1) hoặc <chip>-k (arm-2...). -Yes: tự trả lời có." -ForegroundColor DarkGray
}
$MenuItems = @(
    @("Máy ảo", "doctor", "", "Kiểm & sửa môi trường"), @("Máy ảo", "start", "", "Bật Ubuntu (+ VM SIEM) và worker"),
    @("Máy ảo", "stop", "", "Dừng worker, tắt Ubuntu"),
    @("Mẫu", "push", "", "Gửi mẫu (.zip) vào Ubuntu"), @("Mẫu", "run", "", "Chạy hàng đợi (cô lập)"),
    @("Mẫu", "run", "inetsim", "Chạy hàng đợi, mạng giả INetSim"), @("Mẫu", "run", "realtime", "Chạy hàng đợi + realtime → Wazuh/Splunk"),
    @("Mẫu", "selftest", "", "Selftest 4 chip (lành tính)"), @("Mẫu", "pull", "", "Lấy kết quả về laptop"),
    @("Theo dõi", "watch", "", "Bảng trạng thái (tự làm mới)"), @("Theo dõi", "console", "", "Console 1 máy IoT"),
    @("Realtime", "realtime", "follow", "Theo dõi realtime mọi máy"), @("Realtime", "siem", "status", "VM SIEM: trạng thái + gửi thử"),
    @("Cài & kiểm", "check", "", "Kiểm môi trường Ubuntu")
)
function Menu {
    while ($true) {
        Write-Host ""; Banner
        $g = ""
        for ($i = 0; $i -lt $MenuItems.Count; $i++) {
            $m = $MenuItems[$i]
            if ($m[0] -ne $g) { Write-Host "  $($m[0])" -ForegroundColor White; $g = $m[0] }
            $cmd = "lab $($m[1])" + $(if ($m[2] -eq "inetsim") { " -Inetsim" } elseif ($m[2] -eq "realtime") { " -Realtime" } elseif ($m[2] -eq "follow") { " -Follow" } elseif ($m[2]) { " $($m[2])" } else { "" })
            Write-Host ("    {0,2}  " -f ($i + 1)) -ForegroundColor Green -NoNewline
            Write-Host $m[3].PadRight(42) -NoNewline; Write-Host " $cmd" -ForegroundColor DarkGray
        }
        Write-Host "     0  Thoát   (.\lab.ps1 help: đủ lệnh)" -ForegroundColor Green
        $x = Read-Host "Chọn"
        if (-not $x -or $x -eq "0") { return }
        if ($x -match '^\d+$' -and [int]$x -le $MenuItems.Count) {
            $m = $MenuItems[[int]$x - 1]
            $script:Inetsim = ($m[2] -eq "inetsim"); $script:Realtime = ($m[2] -eq "realtime"); $script:Follow = ($m[2] -eq "follow")
            $a = if ($m[2] -eq "status") { "status" } else { "" }
            if ($m[1] -eq "console") { $a = Read-Host "Máy (arm, mips, mipsel, x86, arm-2...)" }
            try { Main $m[1] $a @() } catch { Write-Host $_ -ForegroundColor Red }
            $script:Inetsim = $false; $script:Realtime = $false; $script:Follow = $false
        }
    }
}

function Main([string]$c, [string]$a, [string[]]$rest) {
    $flags = @()
    if ($Inetsim) { $flags += "--inetsim" }
    if ($Realtime) { $flags += "--realtime" }
    $all = @($a) + @($rest) | Where-Object { $_ }
    switch ($c) {
        "doctor" { Doctor }
        "start" { CmdStart }
        "stop" { CmdStop }
        "siem" { SiemCmd $a }
        "status" { Sb "status" | Out-Null }
        "watch" { Sb "watch" | Out-Null }
        "queue" { Sb "queue" | Out-Null }
        "tmux" { Sb "tmux" | Out-Null }
        "run" {
            foreach ($x in $all) { if ($Chips -notcontains $x) { Die "Cách dùng: .\lab.ps1 run [arm|mips|mipsel|x86] [-Inetsim] [-Realtime]" } }
            LoadConf; Sb ("run --max-parallel $($script:MaxParallel) " + (SafeArgs ($flags + $all))) | Out-Null
        }
        "selftest" { Sb ("selftest " + (SafeArgs ($flags + $all))) | Out-Null }
        "realtime" {
            $f = @(); if ($Follow) { $f += "--follow" }; if ($Test) { $f += "--test" }
            Sb ("realtime " + (SafeArgs ($f + $all))) | Out-Null
        }
        "check" { Sb ("check " + (SafeArgs $all)) | Out-Null }
        "net" { Sb ("net " + (SafeArgs $all)) | Out-Null }
        "path" { Sb ("path " + (SafeArgs $all)) | Out-Null }
        "console" {
            if ($a -notmatch '^(arm|mips|mipsel|x86)(-([1-9]|10))?$') { Die "Cách dùng: .\lab.ps1 console <arm|mips|mipsel|x86>[-k]  (vd arm, arm-2)" }
            Sb "console $a" | Out-Null
        }
        "install" { Say "install chạy TRONG Ubuntu sandbox: mở cửa sổ VMware (hoặc ssh vào), clone repo rồi chạy: bash emu/sandbox/lab.sh install (README mục 10.4)" }
        "push" { CmdPush $a }
        "pull" { CmdPull }
        "menu" { Menu }
        "help" { ShowHelp }
        default { ShowHelp }
    }
}

Main $Command $Arg $Rest

