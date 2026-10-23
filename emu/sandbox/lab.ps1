<#
lab.ps1 — LỆNH DUY NHẤT của sandbox trên Windows (bản Linux: lab.sh, cùng bộ lệnh). Laptop Windows điều khiển máy
ảo Ubuntu sandbox qua SSH (mạng Host-only); mọi việc trong Ubuntu lab.ps1 gửi qua SSH, không cần gọi file nào khác.
Chạy được trên Windows PowerShell 5.1.

  .\lab.ps1                 menu: chọn bằng số, mọi lựa chọn (chip, mạng, realtime, Wazuh/Splunk) script tự hỏi
  .\lab.ps1 help            đủ lệnh, theo nhóm
  .\lab.ps1 <lệnh>          vd: run, selftest, watch, console, realtime-setup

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
    $script:LogVmx = $c["WAZUH_SPLUNK_VMX_PATH"]; $script:LogVbox = $c["WAZUH_SPLUNK_VBOX_NAME"]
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
    if ($script:LogVmx -or $script:LogVbox) { LogVmStart }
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
    if ((LogVmRunning) -and (AskYN "Tắt luôn máy Wazuh/Splunk?" "n")) { LogVmStop }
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
# ---------------------------------------------------------------- máy ảo Wazuh / Splunk (headless, lab start tự bật)
function LogVmRunning {
    switch ($script:Mode) {
        "vmware" { if (-not $script:LogVmx) { return $false }; return ((& $script:Vmrun list 2>$null) -match [regex]::Escape($script:LogVmx)).Count -gt 0 }
        "virtualbox" { if (-not $script:LogVbox) { return $false }; return ((& $script:VBoxM list runningvms 2>$null) -match [regex]::Escape("`"$($script:LogVbox)`"")).Count -gt 0 }
        default { return $false }
    }
}
function LogVmStart {
    if (LogVmRunning) { Say "Máy Wazuh/Splunk đang chạy."; return }
    switch ($script:Mode) {
        "vmware" {
            if (-not (Test-Path $script:LogVmx)) { Warn "lab.conf: WAZUH_SPLUNK_VMX_PATH không đúng, bỏ qua máy Wazuh/Splunk"; return }
            Say "PS> vmrun -T ws start `"$($script:LogVmx)`" nogui"; & $script:Vmrun -T ws start $script:LogVmx nogui
        }
        "virtualbox" { Say "PS> VBoxManage startvm `"$($script:LogVbox)`" --type headless"; & $script:VBoxM startvm $script:LogVbox --type headless }
        default { Warn "Chế độ $($script:Mode): tự bật máy Wazuh/Splunk bằng tay." }
    }
}
function LogVmStop {
    if (-not (LogVmRunning)) { return }
    switch ($script:Mode) {
        "vmware" { Say "PS> vmrun -T ws stop `"$($script:LogVmx)`" soft"; & $script:Vmrun -T ws stop $script:LogVmx soft }
        "virtualbox" { Say "PS> VBoxManage controlvm `"$($script:LogVbox)`" acpipowerbutton"; & $script:VBoxM controlvm $script:LogVbox acpipowerbutton }
    }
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
$ReHost = '^[A-Za-z0-9.-]+$'; $RePort = '^\d{1,5}$'

# ---------------------------------------------------------------- cài đặt realtime (lưu trong sandbox.conf của Ubuntu)
function RtLoad {
    $script:Rt = @{ RT_SYSLOG = ""; RT_HEC_URL = ""; RT_HEC_TOKEN = ""; HOSTONLY_IP = "" }
    $lines = Sbq "conf get RT_SYSLOG RT_HEC_URL RT_HEC_TOKEN HOSTONLY_IP"
    foreach ($l in @($lines)) { if ($l -match '^([A-Z_]+)=(.*)$') { $script:Rt[$Matches[1]] = $Matches[2] } }
}
function RtTo {
    if ($script:Rt.RT_SYSLOG) { return "Wazuh " + ($script:Rt.RT_SYSLOG -replace '/.*$', '') }
    if ($script:Rt.RT_HEC_URL) { return "Splunk " + (($script:Rt.RT_HEC_URL -replace '^https?://', '') -replace '/.*$', '') }
    return "không gửi đi (chỉ ghi file trong Ubuntu)"
}
# IP của laptop trên mạng Host-only (VMware: VMnet1; VirtualBox: Host-Only Network)
function LaptopHostOnlyIp {
    foreach ($n in @("VMware Network Adapter VMnet1", "VirtualBox Host-Only Network")) {
        try { $a = Get-NetIPAddress -InterfaceAlias $n -AddressFamily IPv4 -ErrorAction Stop | Select-Object -First 1; if ($a) { return $a.IPAddress } } catch { }
    }
    if ($script:VmIp) { return ($script:VmIp -replace '\.\d+$', '.1') }
    return ""
}
# Wazuh/Splunk chạy ngay trên laptop (Splunk Enterprise cho Windows; Wazuh thì qua Docker/WSL): mở tường lửa Windows
function LaptopFirewall([string]$port, [string]$proto) {
    Title "Tường lửa của laptop (Wazuh/Splunk chạy ngay trên laptop)"
    $cmd = "New-NetFirewallRule -DisplayName 'IoT sandbox realtime $port' -Direction Inbound -Protocol $($proto.ToUpper()) -LocalPort $port -RemoteAddress $($script:VmIp) -Action Allow"
    Fix "cho Ubuntu sandbox ($($script:VmIp)) tới cổng $port/$proto của laptop" @($cmd) -Admin | Out-Null
}
# Ubuntu dò mạng Host-only, cho chọn 1 máy → $script:Found (ip, kind, port, proto) hoặc $null
function RtDiscover {
    Say "  Ubuntu đang dò mạng Host-only tìm Wazuh / Splunk (khoảng 5 giây)..."
    $found = @(Sbq "realtime --discover" | Where-Object { $_ -like "FOUND|*" })
    if ($found.Count -eq 0) {
        Warn "Không thấy máy nào. Máy Wazuh/Splunk đã bật chưa? Card mạng của nó phải là Host-only (VMware: VMnet1) như Ubuntu"
        Info "  (Wazuh OVA và Splunk Enterprise import vào VMware thường để NAT: VM Settings → Network Adapter → Custom: VMnet1)."
        return $null
    }
    $opts = @($found | ForEach-Object { $f = $_ -split '\|', 6; "$($f[1])  $($f[5])" }) + @("Không phải máy nào ở trên (tự gõ)")
    $c = Choose "Thấy $($found.Count) máy. Chọn máy nhận:" 1 $opts
    if ($c -gt $found.Count) { return $null }
    $f = $found[$c - 1] -split '\|', 6
    return @{ ip = $f[1]; kind = $f[2]; port = $f[3]; proto = $f[4] }
}

# SplunkAuto: tạo index iot_sandbox + bật HEC + token qua API 8089 (chạy trong Ubuntu). Ghim vân tay chứng chỉ 8089 do
# người dùng xác nhận; mật khẩu gõ ẩn, đi qua stdin của ssh, không lưu.
function SplunkAuto([string]$hostn, [string]$port, [string]$scheme) {
    $fp = @(Sbq "splunk-setup --host $hostn --fingerprint") | Where-Object { $_ -like "FINGERPRINT|*" } | Select-Object -First 1
    if (-not $fp) { Warn "Không kết nối được $($hostn):8089 (cổng quản trị Splunk)."; return $false }
    $fp = $fp.Substring(12)
    Say "  Vân tay chứng chỉ cổng 8089 của Splunk: $fp"
    Say "  So trên máy Splunk: sudo /opt/splunk/bin/splunk cmd openssl x509 -in /opt/splunk/etc/auth/server.pem -noout -fingerprint -sha256"
    if (-not (AskYN "  Vân tay khớp?" "n")) { Warn "Chưa xác nhận vân tay: không gửi mật khẩu, chuyển sang làm tay."; return $false }
    $sec = Read-Host "  Mật khẩu admin Splunk (không hiện, không lưu)" -AsSecureString
    $b = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($sec)
    $plain = [Runtime.InteropServices.Marshal]::PtrToStringBSTR($b)
    [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($b)
    $https = if ($scheme -eq "https") { " --https" } else { "" }
    NeedSsh
    $a = (SshArgs) + @("-o", "BatchMode=yes", (Target), "sandbox splunk-setup --host $hostn --pin $fp --hec-port $port$https")
    $out = @($plain | & ssh @a 2>$null)
    $plain = $null
    $out | Where-Object { $_ -notlike "INDEX|*" } | ForEach-Object { Write-Host "  $_" }
    if (-not ($out | Where-Object { $_ -like "INDEX|*" })) { Warn "Tự động chưa xong, chuyển sang làm tay."; return $false }
    return $true
}

function WizRealtime {
    LoadConf; DetectVirt
    Title "Cài đặt realtime"
    RtLoad
    Say "  Realtime đọc strace/sar từ RAM máy IoT (trễ < 1 s, không đổi gì trong máy). Hiện tại: gửi tới $(RtTo)"
    $r = $script:Rt; $port = ""; $proto = "tcp"; $scheme = "http"; $hostn = ""; $kind = ""
    $cur = 1; if ($r.RT_SYSLOG) { $cur = 2 }; if ($r.RT_HEC_URL) { $cur = 3 }
    $found = $null
    $c = Choose "Bước 1/2 · Gửi sự kiện realtime tới đâu?" $cur @("Tự tìm máy Wazuh / Splunk đã cài sẵn (Ubuntu dò mạng Host-only)",
        "Wazuh (tự gõ IP)", "Splunk (tự gõ IP)", "Không gửi (chỉ ghi file live/events.jsonl trong Ubuntu)")
    switch ($c) {
        1 {
            $found = RtDiscover
            if ($found) { $kind = $found.kind }
            else { $k = Choose "Gửi tới" 1 @("Wazuh (tự gõ IP)", "Splunk (tự gõ IP)", "Không gửi"); $kind = @("wazuh", "splunk", "")[$k - 1] }
        }
        2 { $kind = "wazuh" } 3 { $kind = "splunk" } default { $kind = "" }
    }
    switch ($kind) {
        "wazuh" {
            $h = if ($found) { $found.ip } else { ($r.RT_SYSLOG -split ':')[0] }
            $p0 = if ($r.RT_SYSLOG -match ':(\d+)') { $Matches[1] } else { "514" }
            $hostn = AskStr "IP máy Wazuh" $h $ReHost
            $port = AskStr "Cổng syslog của Wazuh" $p0 $RePort
            $proto = if ((Choose "Giao thức" 1 @("TCP (khuyên dùng: không mất sự kiện)", "UDP")) -eq 2) { "udp" } else { "tcp" }
            $pairs = @("RT_SYSLOG=$($hostn):$port/$proto", "RT_HEC_URL=", "RT_HEC_TOKEN=")
        }
        "splunk" {
            $hp = ($r.RT_HEC_URL -replace '^https?://', '') -replace '/.*$', ''
            $h = if ($found) { $found.ip } else { ($hp -split ':')[0] }
            $p0 = if ($hp -match ':(\d+)$') { $Matches[1] } else { "8088" }
            $hostn = AskStr "IP máy Splunk" $h $ReHost
            $port = AskStr "Cổng HTTP Event Collector" $p0 $RePort
            $cs = if (($found -and $found.proto -eq "https") -or $r.RT_HEC_URL -like "https:*") { 2 } else { 1 }
            $ca = ""
            if ((Choose "Kết nối" $cs @("http (đơn giản, mạng Host-only riêng của lab)", "https (cần file chứng chỉ CA của Splunk trong Ubuntu)")) -eq 2) {
                $scheme = "https"
                $ca = AskStr "Đường dẫn file CA của Splunk TRONG Ubuntu (vd /home/sandbox/splunk_ca.pem)" "" '^/[A-Za-z0-9._/-]+$'
            }
            $how = Choose "Cài phía Splunk (index, HEC, token)" 1 @("Tự động: script tạo index iot_sandbox, bật HEC, tạo token (cần mật khẩu admin Splunk, không lưu)",
                "Tự làm trên web Splunk rồi dán token")
            if ($how -eq 1 -and (SplunkAuto $hostn $port $scheme)) {
                $pairs = @("RT_HEC_CA=$ca")       # RT_HEC_URL, RT_HEC_TOKEN đã được ghi trong Ubuntu
            } else {
                if (-not $r.RT_HEC_TOKEN) {
                    Say "  Trên Splunk Enterprise (web http://$($hostn):8000, đăng nhập admin):"
                    $ssl = if ($scheme -eq "http") { ", BỎ chọn Enable SSL (đang chọn http)" } else { "" }
                    Say "    1. Settings → Indexes → New Index → Index Name: iot_sandbox → Save"
                    Say "    2. Settings → Data inputs → HTTP Event Collector → Global Settings: All Tokens = Enabled,"
                    Say "       cổng $port$ssl → Save"
                    Say "    3. New Token → Name: iot-sandbox → Next → Index: iot_sandbox → Review → Submit → chép Token Value"
                }
                $hint = if ($r.RT_HEC_TOKEN) { " (Enter giữ token cũ $($r.RT_HEC_TOKEN.Substring(0, [Math]::Min(4, $r.RT_HEC_TOKEN.Length)))…)" } else { "" }
                $tok = AskStr "Token HEC$hint" $r.RT_HEC_TOKEN '^[A-Za-z0-9-]+$'
                $pairs = @("RT_SYSLOG=", "RT_HEC_URL=$($scheme)://$($hostn):$port/services/collector/event", "RT_HEC_TOKEN=$tok", "RT_HEC_CA=$ca")
            }
        }
        default { $pairs = @("RT_SYSLOG=", "RT_HEC_URL=", "RT_HEC_TOKEN=") }
    }
    if ($null -eq (Sbq ("conf set " + (SafeArgs $pairs)))) { Die "Không lưu được cài đặt trong Ubuntu (giá trị không hợp lệ?)" }
    RtLoad
    Ok "Đã lưu: gửi tới $(RtTo)"
    if (-not $kind) { return }

    Title ("Bước 2/2 · Nối với " + $(if ($kind -eq "wazuh") { "Wazuh" } else { "Splunk" }) + " (làm 1 lần)")
    $lip = LaptopHostOnlyIp
    if ($hostn -ne $lip) {
        switch ($script:Mode) {
            "vmware" {
                $v = AskStr "Máy này là máy ảo trên laptop? Gõ file .vmx để lab start tự bật nó (Enter: không)" $script:LogVmx
                if ($v -and -not (Test-Path $v)) { Warn "Không thấy file $v (vẫn lưu)" }
                SetConf "WAZUH_SPLUNK_VMX_PATH" $v
            }
            "virtualbox" { SetConf "WAZUH_SPLUNK_VBOX_NAME" (AskStr "Máy này là máy ảo VirtualBox? Gõ tên để lab start tự bật nó (Enter: không)" $script:LogVbox) }
        }
    } else { SetConf "WAZUH_SPLUNK_VMX_PATH" ""; SetConf "WAZUH_SPLUNK_VBOX_NAME" "" }
    if ($kind -eq "wazuh") {
        Say "  Trên máy Wazuh (Wazuh OVA: đăng nhập wazuh-user / wazuh, rồi sudo -i):"
        Say "  thêm vào /var/ossec/etc/ossec.conf (trong <ossec_config>), rồi: systemctl restart wazuh-manager"
        Say "    <remote>"; Say "      <connection>syslog</connection>"; Say "      <port>$port</port>"
        Say "      <protocol>$proto</protocol>"; Say "      <allowed-ips>$($script:VmIp)</allowed-ips>"; Say "    </remote>"
        Say "  và chép emu\sandbox\realtime\wazuh_local_rules.xml vào cuối /var/ossec/etc/rules/local_rules.xml"
        Say "  (để sự kiện thành cảnh báo trên dashboard https://$hostn, mục Threat Hunting, lọc rule.groups: iot-sandbox)."
    } else {
        Say "  HEC đã bật, token gắn index iot_sandbox. Xem trên Splunk: Search → index=iot_sandbox | stats count by sourcetype"
    }
    if ($hostn -eq $lip) { LaptopFirewall $port $proto }
    if (AskYN "  Gửi thử 1 sự kiện tới $(RtTo)?" "y") {
        if ((Sb "realtime --test") -ne 0) { Warn "Chưa gửi được. Kiểm: $(RtTo) có nghe cổng $port không; tường lửa của máy đó; Wazuh: allowed-ips." }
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
    RtLoad
    $rt = Choose "Bước 4/4 · Theo dõi realtime?" 1 @("Không", "Có: gửi tới $(RtTo), tốc độ $(RtSpeed)", "Có, nhưng đổi cài đặt realtime trước",
        "Có, bằng forwarder trong máy IoT (busybox tail | nc): trễ thấp hơn nhưng chậm chương trình, lệch sar; kết quả để riêng")
    $rtTxt = "không"
    if ($rt -eq 3) { WizRealtime; RtLoad }
    if ($rt -eq 4) { $args2 += @("--realtime", "agent"); $rtTxt = "forwarder trong máy → $(RtTo)" }
    elseif ($rt -ge 2) { $args2 += "--realtime"; $rtTxt = "có → $(RtTo)" }
    $kindTxt = if ($what -eq "selftest") { "chạy thử lành tính (busybox)" } elseif ($args2 -contains "--benign") { "lành tính tự build" } else { "mẫu trong hàng đợi" }
    Write-Host ""; Write-Host "  Sẽ chạy: " -ForegroundColor White -NoNewline; Write-Host "$kindTxt · $chipsTxt · $netTxt · realtime $rtTxt"
    if (-not (AskYN "  Bắt đầu?" "y")) { return }
    if ($what -eq "run") { Sb ("run --max-parallel $($script:MaxParallel) " + (SafeArgs $args2)) | Out-Null }
    else { Sb ("selftest " + (SafeArgs $args2)) | Out-Null }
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
    switch (Choose "Làm gì?" 1 @("Kiểm & sửa môi trường (lần đầu, hoặc khi có lỗi)", "Cài đặt realtime: Wazuh / Splunk, tốc độ")) {
        1 { Doctor } 2 { WizRealtime }
    }
}

# ---------------------------------------------------------------- menu: cây, đi tuần tự từ trên xuống
function Banner {
    $where = if (Test-Path $ConfPath) { $c = ReadKV $ConfPath; "laptop → $($c['VM_USER'])@$($c['VM_IP']) qua SSH" } else { "laptop, chưa có lab.conf (bước 1 sẽ tạo)" }
    Write-Host "━━━ IoT sandbox ━━━  " -ForegroundColor White -NoNewline; Write-Host $where
}
$MenuTree = @(
    @("1", "prepare", "Chuẩn bị", @("Kiểm & sửa môi trường", "Cài đặt realtime (Wazuh / Splunk, tốc độ)")),
    @("2", "start", "Bật sandbox", @()),
    @("3", "push", "Gửi mẫu vào Ubuntu", @()),
    @("4", "run-any", "Chạy", @("Mẫu trong hàng đợi / lành tính tự build / chạy thử", "rồi hỏi: chip → mạng → realtime")),
    @("5", "watch-any", "Theo dõi", @("Bảng trạng thái", "Console 1 máy IoT", "Realtime")),
    @("6", "pull", "Lấy kết quả về laptop", @()),
    @("7", "stop", "Tắt sandbox", @())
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
    Write-Host ""; Write-Host "  Chạy .\lab.ps1 (không kèm gì) để mở menu, đi lần lượt từ 1 tới 7:"; Write-Host ""
    ShowTree
    Write-Host ""
    Write-Host "  Lệnh tắt (không kèm gì là hỏi như menu): " -ForegroundColor White -NoNewline
    Write-Host "doctor · realtime-setup · start · push · run · selftest · watch · console · realtime · convert · pull · stop"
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
        "realtime-setup" { WizRealtime }
        "realtime-test" { Sb "realtime --test" | Out-Null }
        "check" { Sb ("check " + (SafeArgs $all)) | Out-Null }
        "net" { Sb ("net " + (SafeArgs $all)) | Out-Null }
        "conf" { Sb ("conf " + (SafeArgs $all)) | Out-Null }
        "convert" { Sb ("convert " + (SafeArgs $all)) | Out-Null }
        "path" { Sb ("path " + (SafeArgs $all)) | Out-Null }
        "install" { Say "install chạy TRONG Ubuntu sandbox: mở cửa sổ VMware (hoặc ssh vào), clone repo rồi chạy: bash emu/sandbox/lab.sh install (README mục 10.4)" }
        "push" { CmdPush $a }
        "pull" { CmdPull }
        "menu" { Menu }
        "help" { ShowHelp }
        default { ShowHelp }
    }
}

Main $Command $Arg $Rest
