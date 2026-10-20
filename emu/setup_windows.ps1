# Cài môi trường giả lập trên Windows: WSL2 + Ubuntu 24.04, rồi chạy emu/setup_env.sh
# bên trong Ubuntu (QEMU, chọn máy ảo CIC, gói Python cho máy ảo, tuỳ chọn Docker Engine trong WSL2).
# Hướng dẫn: emu/README.md.
#
# Chạy trong PowerShell (không cần mở bằng Administrator, script sẽ hỏi khi cần):
#   powershell -ExecutionPolicy Bypass -File emu\setup_windows.ps1

$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [Text.Encoding]::UTF8
$env:WSL_UTF8 = '1'   # wsl.exe in ra UTF-8 thay vì UTF-16 (WSL 0.64 trở lên)

$Distro  = 'Ubuntu-24.04'
$RepoUrl = 'https://github.com/Mrgintamago/Squad_3_IOT.git'
$RepoDir = 'Squad_3_IOT'          # clone vào ~/Squad_3_IOT BÊN TRONG Ubuntu, không vào ổ C:
$MinBuild = 19041                 # Windows 10 2004; wsl --install cần từ bản này

function Say($m)  { Write-Host $m }
function Warn($m) { Write-Host "`n[LƯU Ý] $m" -ForegroundColor Yellow }
function Fail($m) { Write-Host "`n[LỖI] $m" -ForegroundColor Red }

function Ask-YN([string]$q, [string]$def = 'n') {
    $hint = if ($def -eq 'y') { '[Y/n]' } else { '[y/N]' }
    while ($true) {
        $a = Read-Host "$q $hint"
        if ([string]::IsNullOrWhiteSpace($a)) { $a = $def }
        switch -Regex ($a.Trim().ToLower()) {
            '^(y|yes|c|co|có)$'       { return $true }
            '^(n|no|k|khong|không)$'  { return $false }
            default { Say 'Gõ y (có) hoặc n (không).' }
        }
    }
}

function Test-Admin {
    $id = [Security.Principal.WindowsIdentity]::GetCurrent()
    return ([Security.Principal.WindowsPrincipal]$id).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

# Mở lại chính script này bằng quyền Administrator (Windows hiện hộp thoại UAC).
function Request-Admin([string]$why) {
    if (Test-Admin) { return $true }
    Warn "Cần quyền Administrator để: $why. Windows sẽ hiện hộp thoại UAC hỏi cho phép."
    if (-not (Ask-YN 'Mở lại script bằng quyền Administrator?' 'y')) { return $false }
    $argList = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`""
    Start-Process powershell.exe -Verb RunAs -ArgumentList $argList
    Say 'Đã mở cửa sổ PowerShell mới (Administrator). Tiếp tục ở cửa sổ đó; cửa sổ này thoát.'
    exit 0
}

function Invoke-Wsl([string[]]$a) {
    $out = & wsl.exe @a 2>&1 | Out-String
    return ($out -replace "`0", '').Trim()   # bỏ ký tự NUL nếu wsl.exe vẫn in UTF-16
}

function Get-WslState {
    $s = [ordered]@{ Installed = $false; DefaultVersion = ''; Distros = @(); HasDistro = $false; DistroVersion = '' }
    if (-not (Get-Command wsl.exe -ErrorAction SilentlyContinue)) { return $s }
    $status = Invoke-Wsl @('--status')
    if ($LASTEXITCODE -ne 0) { return $s }   # WSL chưa cài: wsl.exe chỉ in hướng dẫn cài, mã lỗi khác 0
    $s.Installed = $true
    # Dòng "Default Version" có thể bị dịch theo ngôn ngữ Windows; không tìm thấy thì để trống.
    if ($status -match '(?im)^\s*Default Version:\s*(\d)') { $s.DefaultVersion = $Matches[1] }
    $list = Invoke-Wsl @('-l', '-v')
    foreach ($line in ($list -split "`r?`n" | Select-Object -Skip 1)) {
        $t = ($line -replace '^\s*\*?\s*', '') -split '\s+'
        if ($t.Count -ge 3 -and $t[0]) {
            $s.Distros += "$($t[0]) (WSL$($t[2]), $($t[1]))"
            if ($t[0] -eq $Distro) { $s.HasDistro = $true; $s.DistroVersion = $t[2] }
        }
    }
    return $s
}

function Show-Status {
    Say "`n==== Hiện trạng máy ===="
    $os = Get-CimInstance Win32_OperatingSystem
    $build = [int]$os.BuildNumber
    Say "Windows       : $($os.Caption), build $build"
    if ($build -lt $MinBuild) { Warn "Build $build quá cũ, cần từ $MinBuild (Windows 10 2004) trở lên để dùng WSL2. Cập nhật Windows trước." }

    $cpu = Get-CimInstance Win32_Processor | Select-Object -First 1
    $cs  = Get-CimInstance Win32_ComputerSystem
    if ($cs.HypervisorPresent) {
        Say 'Ảo hoá       : hypervisor đang chạy (đủ cho WSL2)'
    } elseif ($cpu.VirtualizationFirmwareEnabled) {
        Say 'Ảo hoá       : đã bật trong BIOS/UEFI'
    } else {
        Warn 'Ảo hoá (Intel VT-x / AMD-V) có vẻ CHƯA bật trong BIOS/UEFI. WSL2 cần bật. Vào BIOS bật "Virtualization Technology"/"SVM Mode", hoặc xem Task Manager > Performance > CPU > Virtualization.'
    }

    $w = Get-WslState
    if (-not $w.Installed) {
        Say 'WSL          : CHƯA cài'
    } else {
        Say "WSL          : đã cài, phiên bản mặc định: WSL$($w.DefaultVersion)"
        Say "Distro       : $(if ($w.Distros) { $w.Distros -join '; ' } else { '(chưa có distro nào)' })"
        if ($w.HasDistro) {
            Say "$Distro : có, chạy WSL$($w.DistroVersion)"
            $bp = Get-ChildItem 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Lxss' -ErrorAction SilentlyContinue |
                  ForEach-Object { Get-ItemProperty $_.PSPath } | Where-Object { $_.DistributionName -eq $Distro } |
                  Select-Object -First 1 -ExpandProperty BasePath
            if ($bp) { Say "  Ổ đĩa Linux (ext4.vhdx) nằm ở: $bp" }
            Say "  Mở file Linux từ Explorer: \\wsl.localhost\$Distro\home"
        } else {
            Say "$Distro : CHƯA có"
        }
    }

    $dd = Test-Path "$env:ProgramFiles\Docker\Docker\Docker Desktop.exe"
    Say "Docker Desktop : $(if ($dd) { "đã cài ($env:ProgramFiles\Docker\Docker)" } else { 'không có' })"
    Say '(Docker Engine trong WSL2 được kiểm tra/cài bởi emu/setup_env.sh bên trong Ubuntu.)'
    return $w
}

function Install-Wsl {
    Say "`n==== Cài WSL2 + $Distro ===="
    $w = Get-WslState
    if ($w.HasDistro -and $w.DistroVersion -eq '2') { Say "$Distro đã có và chạy WSL2, bỏ qua."; return }

    if (-not $w.Installed) {
        Say @"
Bước A (cần Administrator, làm 1 lần): bật WSL, chưa cài distro.
  Lệnh: wsl --install --no-distribution
  - Bật 2 tính năng Windows: "Windows Subsystem for Linux" và "Virtual Machine Platform"
  - Cài WSL bản mới, mặc định WSL2
  - Thường phải KHỞI ĐỘNG LẠI Windows. Sau đó chạy lại script này bằng tài khoản thường, chọn 2 lần nữa
    để làm bước B (cài $Distro cho đúng tài khoản Windows của bạn).
"@
        if (-not (Ask-YN 'Làm bước A?' 'y')) { return }
        if (-not (Request-Admin 'bật tính năng Windows và cài WSL')) { return }
        & wsl.exe --install --no-distribution
        Warn 'Nếu Windows báo cần khởi động lại: khởi động lại, mở PowerShell THƯỜNG (không Administrator), chạy lại script, chọn 2.'
        return
    }

    if (Test-Admin) {
        Warn "Cửa sổ này đang chạy Administrator. $Distro sẽ được cài cho tài khoản đang chạy cửa sổ này. Nếu UAC đã hỏi một tài khoản admin KHÁC tài khoản của bạn, hãy thoát và chạy lại script trong PowerShell thường."
        if (-not (Ask-YN 'Vẫn cài trong cửa sổ này?' 'n')) { return }
    }
    if ($w.HasDistro) {
        Say "Bước B: $Distro đang chạy WSL$($w.DistroVersion), chuyển sang WSL2 (vài phút, không cần Administrator)."
        if (-not (Ask-YN 'Chuyển?' 'y')) { return }
        & wsl.exe --set-default-version 2
        & wsl.exe --set-version $Distro 2
        return
    }
    Say @"
Bước B (không cần Administrator): cài distro $Distro cho tài khoản Windows hiện tại.
  Lệnh: wsl --set-default-version 2 ; wsl --install -d $Distro
  - $Distro là một máy Linux nhẹ chạy trong máy ảo của WSL2. Ổ đĩa là 1 file ext4.vhdx trong thư mục
    người dùng (%LOCALAPPDATA%), chỉ chiếm chỗ khi có dữ liệu. Vị trí chính xác: chọn 1 sau khi cài.
  - Cửa sổ Ubuntu sẽ hỏi tạo user/mật khẩu Linux (dùng cho sudo trong Ubuntu). Tạo xong gõ 'exit'
    rồi quay lại đây chọn 3.
"@
    if (-not (Ask-YN 'Làm bước B?' 'y')) { return }
    & wsl.exe --set-default-version 2
    & wsl.exe --install -d $Distro
}

function Run-SetupEnv {
    Say "`n==== Clone repo vào Ubuntu và chạy emu/setup_env.sh ===="
    $w = Get-WslState
    if (-not $w.HasDistro) { Fail "Chưa có $Distro. Chọn 2 trước."; return }
    if ($w.DistroVersion -ne '2') { Fail "$Distro đang chạy WSL$($w.DistroVersion), cần WSL2. Chọn 2 để chuyển."; return }
    Say @"
Sẽ làm BÊN TRONG $Distro (không cần quyền Administrator của Windows):
  - Clone repo vào ~/$RepoDir (ổ Linux, nhanh hơn nhiều so với /mnt/c), hoặc 'git pull' nếu đã có
  - Chạy 'bash emu/setup_env.sh --platform wsl2' (tự chọn WSL2), script hỏi mật khẩu sudo của user Linux,
    hỏi cài máy ảo nào (ARM mặc định; MIPSEL, MIPS, x86 tuỳ chọn), cài QEMU, giải nén image CIC, tải gói
    Python cho máy ảo và hỏi có cài Docker Engine trong WSL2 không.
Repo riêng tư thì git sẽ hỏi đăng nhập GitHub (dùng Personal Access Token thay mật khẩu).
"@
    if (-not (Ask-YN 'Tiếp tục?' 'y')) { return }
    $cmd = "cd ~ && if [ -d $RepoDir/.git ]; then git -C $RepoDir pull --ff-only; else git clone $RepoUrl $RepoDir; fi && cd $RepoDir && bash emu/setup_env.sh --platform wsl2"
    & wsl.exe -d $Distro -- bash -lc $cmd
    Say "`nXong. Hướng dẫn cho máy này: \\wsl.localhost\$Distro\home\<user>\$RepoDir\emu\setup_summary.md"
    Say "Mở lại Ubuntu: wsl -d $Distro    |    Khởi động lại WSL: wsl --shutdown"
}

function Show-DockerHelp {
    Say @"

==== Docker trên Windows: 2 cách ====
1) Docker Engine TRONG WSL2 (nhóm dùng cách này)
   - Cài ở đâu : bên trong $Distro, gói docker.io của Ubuntu; dữ liệu ở /var/lib/docker trong ext4.vhdx.
   - Cài bằng  : chọn 3 trong menu này, khi emu/setup_env.sh hỏi "Cài Docker Engine" thì trả lời y.
   - Cần       : systemd trong WSL2 (setup_env.sh tự bật trong /etc/wsl.conf), sau đó 'wsl --shutdown'.
   - Dùng      : chỉ trong Ubuntu đó, không cần cài gì trên Windows.
2) Docker Desktop (cài trên Windows, có giao diện)
   - Cài ở đâu : $env:ProgramFiles\Docker\Docker; chạy daemon trong distro riêng 'docker-desktop'.
   - Dùng trong Ubuntu: Docker Desktop > Settings > Resources > WSL integration > bật $Distro.
   - Lưu ý     : miễn phí cho cá nhân/giáo dục/doanh nghiệp nhỏ; cài nặng hơn. Script không cài.
Không dùng cả 2 cùng lúc trong một distro: setup_env.sh phát hiện Docker Desktop và hỏi trước.
"@
}

# ---------------------------------------------------------------- menu
while ($true) {
    Write-Host @"

Cài môi trường giả lập IoT trên Windows (WSL2 + Ubuntu 24.04)
  0) Thoát
  1) Kiểm tra hiện trạng (Windows, ảo hoá, WSL, Docker)
  2) Cài WSL2 + $Distro           (bước bật WSL cần Administrator)
  3) Clone repo vào Ubuntu và chạy emu/setup_env.sh (QEMU, máy ảo, Python, Docker trong WSL2)
  4) Giải thích 2 cách dùng Docker trên Windows
"@
    $c = Read-Host 'Chọn 0-4'
    try {
        switch ($c.Trim()) {
            '0' { exit 0 }
            '1' { $null = Show-Status }
            '2' { Install-Wsl }
            '3' { Run-SetupEnv }
            '4' { Show-DockerHelp }
            default { Say 'Chỉ nhận 0-4.' }
        }
    } catch {
        Fail $_.Exception.Message
    }
}
