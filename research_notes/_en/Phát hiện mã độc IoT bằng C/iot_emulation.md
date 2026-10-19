# Emulating IoT devices (ARM / MIPS / MIPSEL / x86) on Windows 11 to run a C malware-detection binary, and how IoT malware sandboxes use emulation

Research date: 2026-10-11. Host: Windows 11 + Docker Desktop + WSL2 + MinGW.
Commands marked **[unverified]** come from general knowledge, not from a fetched source. Test them before putting them in the thesis.

## Q1. QEMU user-mode vs full-system mode; setup in WSL2/Docker; Docker platforms

### Takeaway
User-mode (`qemu-arm`, `qemu-mips`, `qemu-mipsel`) runs one cross-compiled ELF directly on the WSL2 kernel. It's the fastest route to "the C detector runs on ARM/MIPS". Full-system mode (`qemu-system-arm -M virt`, `qemu-system-mips -M malta`) boots a real guest kernel and userland such as OpenWrt, so it's the faithful "simulated IoT device" and matches the dataset's own setup. Docker's binfmt helpers cover ARM but **not 32-bit MIPS**, so for MIPS/MIPSEL use apt `qemu-user-static` in WSL2 or full-system QEMU.

### Cited Findings
- The QEMU user-mode docs list `qemu-arm`, `qemu-armeb`, `qemu-mips` / `qemu-mipsel` (O32 ABI), `qemu-mips64` / `qemu-mips64el` (N64), `qemu-mipsn32(el)`, `qemu-i386` and `qemu-x86_64`. The docs are for QEMU version 11.1.50, the dev tree. — [QEMU user-mode docs](https://www.qemu.org/docs/master/user/main.html)
- `-L path` sets the guest ELF interpreter prefix, which a dynamically linked binary needs. — [QEMU user-mode docs](https://www.qemu.org/docs/master/user/main.html)
- Syscall tracing in user mode uses `QEMU_STRACE` (env var), and its output is "incomplete". The real `strace` does **not** work under user-mode emulation because ptrace isn't implemented. Other limits: restricted clone flags, and host/guest memory-model differences. — [QEMU user-mode docs](https://www.qemu.org/docs/master/user/main.html)
- Docker Desktop supports running and building multi-platform images under emulation by default. It needs "no configuration" because it bundles QEMU in its VM. On plain Linux, install with `docker run --privileged --rm tonistiigi/binfmt --install all`, then check for the `F` flag in `/proc/sys/fs/binfmt_misc/qemu-*`. — [Docker docs, multi-platform](https://docs.docker.com/build/building/multi-platform/)
- tonistiigi/binfmt's documented platforms: linux/amd64, arm64, riscv64, ppc64le, s390x, 386, arm/v7, arm/v6. The emulator list has **no MIPS**. Its sample output shows qemu v6.0.0, which may be stale. — [tonistiigi/binfmt](https://github.com/tonistiigi/binfmt)
- multiarch/qemu-user-static is installed with `docker run --rm --privileged multiarch/qemu-user-static --reset -p yes`. Its README examples cover arm64v8, arm32v6/v7, ppc64le, s390x and i386, and don't mention MIPS. Its example output shows QEMU 4.0.0. — [multiarch/qemu-user-static](https://github.com/multiarch/qemu-user-static)

### Inferences
- **Recommended quick path (WSL2 Ubuntu 24.04) [unverified]:**
  ```bash
  sudo apt update
  sudo apt install qemu-user-static binfmt-support \
       gcc-arm-linux-gnueabihf gcc-mips-linux-gnu gcc-mipsel-linux-gnu gcc-i686-linux-gnu
  arm-linux-gnueabihf-gcc -static -O2 detector.c -o det_arm   -lm
  mips-linux-gnu-gcc      -static -O2 detector.c -o det_mips  -lm
  mipsel-linux-gnu-gcc    -static -O2 detector.c -o det_mipsel -lm
  file det_*                       # confirm "ELF 32-bit MSB/LSB, ARM/MIPS"
  qemu-arm-static ./det_arm  input.csv   # or ./det_arm directly if binfmt is registered
  qemu-mips-static ./det_mips input.csv
  qemu-mipsel-static ./det_mipsel input.csv
  # dynamic build instead: qemu-mipsel -L /usr/mipsel-linux-gnu ./det_mipsel_dyn
  ```
  Static linking avoids the `-L` sysroot step entirely.
- Docker platforms: linux/arm/v7 and linux/arm64 work out of the box on Docker Desktop, and `docker run --platform linux/arm/v7 debian` is a cheap "ARM device". I found no doc listing 32-bit `linux/mips` or `linux/mipsle` official images. Debian publishes `mips64le` images, but that's a 64-bit ABI, not what Mirai-era IoT devices run. [unverified; check `docker manifest inspect debian:bookworm`]
- Without a 32-bit MIPS Docker platform, MIPS/MIPSEL should go through apt qemu-user-static in WSL2 or through full-system QEMU (Q3).
- For the thesis, user mode proves cross-arch correctness, and full-system OpenWrt proves "runs on a simulated device". Plan for both.

### Gaps
- No official current list of Docker Desktop's bundled QEMU binfmt targets. Run `ls /proc/sys/fs/binfmt_misc/` inside a privileged container to check.
- I didn't verify whether Docker Desktop's bundled QEMU registers mips/mipsel handlers.

## Q2. Cross-compilers: Debian/Ubuntu packages, musl, Buildroot toolchains, static linking

### Takeaway
Ubuntu 24.04 (the default WSL distro) ships `gcc-mipsel-linux-gnu` 12.2, and the ARM/MIPS-BE equivalents use the same naming. Build with `-static` so one binary runs both in qemu-user and inside OpenWrt, whose libc is musl, not glibc. That avoids libc mismatch.

### Cited Findings
- `gcc-mipsel-linux-gnu` is in Ubuntu 22.04 (4:10.2.0-1) and Ubuntu 24.04 (4:12.2.0-4) for amd64/arm64/ppc64el hosts. — [packages.ubuntu.com search](https://packages.ubuntu.com/search?keywords=gcc-mipsel-linux-gnu&searchon=names&suite=all&section=all)
- LiSa builds its small guest images with Buildroot, which shows Buildroot as the usual toolchain/rootfs generator for multi-arch sandboxes. — [LiSa](https://github.com/danieluhricek/LiSa)

### Inferences
- OpenWrt uses musl libc. A glibc-dynamic binary from `mips-linux-gnu-gcc` won't find its loader on OpenWrt, so use `-static` (glibc static works for a pure-compute detector with no NSS/DNS calls) or a musl cross toolchain. [unverified]
- musl options: prebuilt toolchains at musl.cc (e.g. `mipsel-linux-musl-cross.tgz`, `mips-linux-musl-cross.tgz`, `arm-linux-musleabi-cross.tgz`, `i686-linux-musl-cross.tgz`), or the OpenWrt SDK for the exact target. Using the toolchain of the target you emulate gives the most authentic result. [unverified; musl.cc not fetched]
- The MinGW gcc on Windows produces PE/Windows binaries only. It's useless for IoT targets, so do all cross builds in WSL2 or a Linux container.
- Keep the generated model code free of floating-point-heavy libs or link `-lm` statically. Some MIPS IoT CPUs lack an FPU (soft-float). QEMU emulates FPU anyway, but for a real-device claim, note the ABI. [unverified]

### Gaps
- I didn't fetch musl.cc or the OpenWrt SDK pages to confirm current file names and versions.
- I didn't verify the `gcc-mips-linux-gnu` and `gcc-arm-linux-gnueabihf` versions; they're assumed to match the mipsel package.

## Q3. Ready-made images: OpenWrt, Buildroot, Debian

### Takeaway
OpenWrt's official QEMU guide gives copy-paste commands for malta-BE, malta-LE, armvirt/armsr and x86. OpenWrt is also what the CIC-YNU-IoTMal sandbox runs, so it's the most defensible choice for this thesis. Buildroot's `qemu_mips32r2_malta_defconfig` and `qemu_arm_vexpress_defconfig` are the build-your-own alternative.

### Cited Findings
- OpenWrt MIPS LE: `qemu-system-mipsel -kernel openwrt-malta-le-vmlinux-initramfs.elf -nographic -m 256`. — [OpenWrt QEMU guide](https://openwrt.org/docs/guide-user/virtualization/qemu)
- OpenWrt MIPS BE with disk and SSH forward: `qemu-system-mips -M malta -nographic -hda openwrt-malta-be-rootfs-ext4.img -kernel openwrt-malta-be-vmlinux.elf -append 'root=/dev/sda console=ttyS0' -nic hostfwd=tcp::1122-:22`. — [OpenWrt QEMU guide](https://openwrt.org/docs/guide-user/virtualization/qemu)
- OpenWrt ARM: `qemu-system-arm -nographic -M virt -m 64 -kernel openwrt-armvirt-zImage-initramfs`. OpenWrt 23+ calls the target `armsr` (versions listed: 25.12.5, 24.10.8, 23.05.6), and 22.03 and earlier call it `armvirt`. — [OpenWrt QEMU guide](https://openwrt.org/docs/guide-user/virtualization/qemu)
- OpenWrt x86: `qemu-system-x86_64 -M q35 -drive file=openwrt-x86_64-combined-ext4.img,id=d0,if=none,bus=0,unit=0 -device ide-hd,drive=d0,bus=ide.0`. Resize first with `qemu-img resize -f raw openwrt-*.img 300M`. — [OpenWrt QEMU guide](https://openwrt.org/docs/guide-user/virtualization/qemu)
- Networking: user-mode NAT gives 10.0.2.0/24, with tap/bridge options also documented. In the guide's test, virtio-net-pci was far faster than e1000. — [OpenWrt QEMU guide](https://openwrt.org/docs/guide-user/virtualization/qemu)
- Buildroot readmes (board/qemu/mips32r2-malta, board/qemu/arm-vexpress) give the QEMU command per defconfig. Malta boots kernel + rootfs.ext2 with a PCnet NIC and user networking. vexpress-a9 boots zImage + DTB + rootfs.ext2 on an SD card with a LAN9118 NIC. The serial console appears in the launching terminal. — [Buildroot malta readme](https://raw.githubusercontent.com/buildroot/buildroot/master/board/qemu/mips32r2-malta/readme.txt), [Buildroot arm-vexpress readme](https://raw.githubusercontent.com/buildroot/buildroot/master/board/qemu/arm-vexpress/readme.txt), [Buildroot list: defconfig tag per qemu command](https://buildroot.uclibc.org/lists/buildroot/2020-April/267893.html)

### Inferences
- Buildroot workflow (WSL2) [unverified exact flags; check the readme]:
  ```bash
  git clone https://gitlab.com/buildroot.org/buildroot.git && cd buildroot
  make qemu_mips32r2el_malta_defconfig   # mipsel; qemu_mips32r2_malta_defconfig for BE; qemu_arm_vexpress_defconfig for ARM
  make -j$(nproc)                         # ~30-60 min; produces output/images/ + output/host/bin/<triple>-gcc
  qemu-system-mipsel -M malta -kernel output/images/vmlinux \
    -drive file=output/images/rootfs.ext2,format=raw -append "rootwait root=/dev/sda" \
    -nographic -net nic,model=pcnet -net user
  ```
  A bonus is that Buildroot also gives you a matching cross-compiler.
- To get the detector into an OpenWrt guest: add `-nic user,hostfwd=tcp::2222-:22`, set a root password, `scp -P 2222 -O det_mipsel root@localhost:/tmp/`, then `ssh -p 2222 root@localhost /tmp/det_mipsel`. With initramfs images, `/tmp` is RAM. [unverified]
- On Windows itself, QEMU for Windows (qemu.weilnetz.de installer) can run these commands natively. Inside WSL2 it's simpler: `sudo apt install qemu-system-mips qemu-system-arm qemu-system-x86`. [unverified]
- Debian also ships armhf/mipsel installer netboot images for malta/vexpress, but they're heavier and less "IoT-like" than OpenWrt.

### Gaps
- I couldn't fetch the Buildroot readmes verbatim, so the command above is reconstructed.
- I didn't check whether OpenWrt 24.10/25.12 still publish malta images in the release download tree.

## Q4. Firmware-emulation frameworks: Firmadyne, FirmAE, EMUX/ARMX, Greenhouse

### Takeaway
These frameworks rehost **vendor firmware images** to find vulnerabilities, typically in web services. They're overkill and fragile for running your own C binary. Cite them as background, and use plain QEMU + OpenWrt/Buildroot for the actual demo.

### Cited Findings
- FirmAE is a fully automated emulation and vulnerability-analysis framework. It raised the emulation success rate from Firmadyne's 16.28% to 79.36% on 1,124 router/IP-camera images from 8 vendors, and it was tested on Ubuntu 20.04. — [FirmAE GitHub](https://github.com/pr0v3rbs/FirmAE)
- Greenhouse (USENIX Security 2023) rehosts a *single service* from firmware in **qemu-user** rather than full-system. It rehosted 2,841 of 7,140 images (39.7%) and found 717 N-day and 26 0-day vulnerabilities. The artifact is a Docker image. — [USENIX page](https://www.usenix.org/conference/usenixsecurity23/presentation/tay), [artifact appendix](https://usenix.org/system/files/usenixsecurity23-appendix-tay.pdf), [paper PDF](https://www.usenix.net/system/files/usenixsecurity23-tay.pdf)
- EMUX (formerly ARMX) by Saumil Shah is a set of scripts, kernels and filesystems that work with QEMU to emulate ARM and MIPS Linux IoT devices. It's distributed as a Docker image (`build-emux-volume`, `build-emux-docker`, `run-emux-docker`), and its targets include the Damn Vulnerable ARM/MIPS Router, a Tenda AC15 and an Archer C9. It was presented at CanSecWest 2022. — [EMUX mirror README](https://github.com/Zzero00/emux), [CanSecWest 2022](https://www.secwest.net/csw22presentations/launching-emux-a-framework-for-emulating-arm-and-mips-iot-devices)

### Inferences
- EMUX is the most usable of the four on Windows, since it's Docker-based. It would let you drop the detector onto an emulated "real" router (e.g. the Damn Vulnerable MIPS Router) for a more realistic demo, with high setup cost. Firmadyne and FirmAE assume a native Ubuntu 20.04 with PostgreSQL, so in WSL2 expect friction. [unverified]
- Thesis framing: whole-system rehosting (Firmadyne/FirmAE/EMUX) is high fidelity but has a low success rate, while user-space rehosting (Greenhouse, Qiling) is practical. Your choice mirrors this trade-off.

### Gaps
- I didn't fetch the canonical therealsaumil/emux repo or the Firmadyne repo directly; the mirror and aggregator say the last push was Aug 2025.

## Q5. How IoT malware datasets/sandboxes collect strace/sar/pcap in emulators

### Takeaway
CIC-YNU-IoTMal 2026 itself ran samples in **QEMU full-system VMs running OpenWrt**, one VM per architecture (ARM/MIPS/MIPSEL/x86) chosen from the ELF header. It recorded `strace` and `sar` (1 s) inside the VM and `tshark` on the tap interface. The sandbox is open-source and Docker-orchestrated. An OpenWrt QEMU guest is therefore the closest match to the data-generating environment.

### Cited Findings
- Dataset: 10,000 IoTPOT malware samples (Mirai, Bashlite/Gafgyt, DarkNexus, Rudedevil, Agent, Generic, Tsunami), with LLM-generated benign samples, run in "QEMU virtual machines running OpenWrt". Architecture is detected from the ELF header. strace records syscalls with timestamps/durations inside the VM, sar records CPU/memory/I/O at 1 s intervals inside the VM, and tshark captures on the virtual tap interface. Citation: Dadkhah et al., "CIC-YNU-IoTMal: A comprehensive multilayer dataset for static and dynamic analysis of IoT malware behavior," *Information Systems* (2026) 102722. — [UNB CIC dataset page](https://unb.ca/cic/datasets/ynu-iot-2026.html)
- Sandbox repo: a FastAPI + MongoDB manager plus QEMU-based workers on Docker network `sandboxnet`. Phase 1 boots the VM, configures networking and runs the sample under strace/sar/tshark. Phase 2 reboots and copies `strace.log` and `sar.out` out. It requires a Linux host with TUN/TAP and privileged containers, runs with `docker compose up --build`, and has an `ALLOW_VM_INTERNET=false` option. The README warns that VMs have live internet "by design". It gives no QEMU machine types, OpenWrt versions or timeout. — [UNBCIC/CIC-YNU-IoTMal-Sandbox](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox)
- A Research Square preprint reports 20,273 binaries (versus UNB's 10,000) and argues that a row-level random split leaks information. Under a per-binary split, 15.8% of attack binaries go undetected. This is a preprint, not peer-reviewed. — [Research Square rs-10427932](https://www.researchsquare.com/article/rs-10427932)
- LiSa supports x86_64, i386, arm, mips and aarch64 via QEMU, with Buildroot guest images. It uses SystemTap kernel modules for syscalls, files and the process tree, Radare2 for static analysis, analyzes DNS/HTTP/Telnet/IRC, and runs on Celery/RabbitMQ. — [LiSa GitHub](https://github.com/danieluhricek/LiSa)
- V-Sandbox (Le & Ngo, IEEE Access vol. 8, 2020, pp. 145768–145786, DOI 10.1109/ACCESS.2020.3014891) is a QEMU-based IoT botnet sandbox with C&C connection support, shared-library support and multi-architecture support, evaluated on 6,141 samples. — [DOAJ record](https://doaj.org/article/bb5a705af0cf4f9cb931d714b9416e12)
- IoT-BDA uses QEMU with a VM pool across CPU architectures, plus a fallback group of older Debian VMs for samples that fail. — [arXiv 2105.11061](https://arxiv.org/pdf/2105.11061)
- IoTPOT (WOOT 2015) is the honeypot that sourced the CIC-YNU samples. — [IoTPOT paper](https://christian-rossow.de/publications/iotpot-woot2015.pdf)
- A user-mode alternative: cyber.wtf emulated the MIPS AcidRain wiper with Qiling (Unicorn-based) in Docker instead of QEMU full-system. That's faster and easier to instrument, but syscall emulation isn't kernel-exact. — [cyber.wtf 2024](https://cyber.wtf/2024/03/28/destructive-iot-malware-emulation-part-1-of-3-environment-setup/)

### Inferences
- The training features (strace/sar) come from a **full-system OpenWrt guest**. If the C detector is ever meant to consume live features on-device, it must run in the same kind of guest. Under qemu-user, `strace` and `sar` aren't available, because ptrace isn't supported (see Q1).
- A thesis demo could reproduce one "worker" by hand: boot OpenWrt malta in QEMU with a tap NIC, `opkg install strace sysstat` (if packaged), run the detector, and run tshark on the host tap. Install tshark on the host side. [unverified package names]
- Safety: run only the *detector* and pre-extracted feature CSVs. Don't execute live malware samples on the personal PC. If you do, use `ALLOW_VM_INTERNET=false` / `-nic none` and no tap to the LAN.

### Gaps
- The exact OpenWrt version, QEMU machine types and per-sample timeout of the CIC-YNU sandbox aren't documented in the README. Read the source (worker code) or the Information Systems paper to get them.
- I couldn't read the V-Sandbox full text to confirm its per-architecture images.

## Q6. Performance/overhead: is latency measured in QEMU representative? Real-hardware alternatives

### Takeaway
No. QEMU TCG timing is **not** representative of real IoT hardware. Overhead is roughly an order of magnitude and varies with configuration, and a fast x86 host can even run an emulated 32-bit MIPS faster than a real 580 MHz router SoC. Report QEMU numbers as relative or functional only, and measure real latency on cheap hardware.

### Cited Findings
- Linaro measured an Android boot under TCG (aarch64 guest on an x86-64 host) at about 10x overhead versus native. Enabling the expensive default pointer-authentication algorithm (QARMA5) worsens it, so the figure is configuration-sensitive. — [Linaro wiki](https://linaro.atlassian.net/wiki/x/CgBP3AY), [Linaro blog](https://www.linaro.org/blog/qemu-a-tale-of-performance-analysis/)
- A 2025 arXiv paper attributes TCG slowdown to its IR step. Its prototype was up to 35x faster than QEMU-TCG on RISC-V-on-x86. — [arXiv 2501.03427](https://arxiv.org/abs/2501.03427)
- User-mode vs system-mode choice substantially changes measured slowdown (2012 context only). — [Fedora devel 2012](https://lists.fedoraproject.org/pipermail/devel/2012-March/164714.html)

### Inferences
- What QEMU validates: endianness correctness (MIPS-BE vs MIPSEL byte order in model weights and feature parsing), the ABI, static binary size, memory footprint (`/usr/bin/time -v` or `/proc/self/status` VmRSS inside the guest), and instruction-count-type metrics. Restricting the guest with `-m 64` gives a credible RAM-constrained test.
- What it doesn't validate: wall-clock latency and CPU%. If you report it, call it "emulated latency (QEMU TCG on <host CPU>)" and compare architectures *relative* to each other with the same host, never as device latency.
- QEMU's `-icount shift=N` gives deterministic virtual time, useful for repeatable comparisons but still not real hardware. [unverified]
- Low-cost real hardware [unverified prices and models, not researched in this pass]: a Raspberry Pi (ARMv7/ARMv8; run armhf static binaries directly) covers ARM. A used OpenWrt router (MediaTek MT7621 = MIPS LE 1004Kc; older Atheros/Qualcomm AR9xxx = MIPS BE) covers MIPS/MIPSEL with the same OpenWrt userland as the dataset. Both are under roughly US$30–60 second-hand.

### Gaps
- I found no published benchmark of QEMU-emulated MIPS32 versus a real MIPS router SoC, or of ARM-on-x86 user-mode versus a Raspberry Pi. If timing matters, measure it yourself.
- I didn't research Raspberry Pi or router prices and models with sources in this pass.
