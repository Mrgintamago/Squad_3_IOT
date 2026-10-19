# Published on-device (host-based) architectures for detecting IoT malware

Scope: architectures where the detector runs on the IoT device itself (or on a router acting as the device). For each one, the notes cover the pipeline (collector → features → model → response), where each part runs, the implementation language, measured cost, and pros and cons. The project context is CIC-YNU-IoTMal 2026 (Call_<syscall> counts from strace windows, sar metrics, pcap flows), LightGBM on 1147 features, deployed to QEMU ARM/MIPS running OpenWrt.

Method note: arXiv PDFs were downloaded and converted with pdftotext, then the sections were read directly. All the papers cited are open access (arXiv, author pages or theses). The IJIS 2023 UZH journal paper was seen only as an abstract or listing and is marked that way.

---

## Q1. Host-based IDS for IoT/embedded Linux using syscalls (kernel module, eBPF, ptrace/strace, auditd): which ran on real ARM/MIPS/OpenWrt-class hardware, and what overhead?

### Takeaway
The only syscall-hooking host IDS in this set measured on real MIPS/ARM consumer IoT devices is HADES-IoT. It is a loadable kernel module (LKM) that hooks `execve` and checks it against a whitelist. On 7 routers and IP cameras it used about 5.5% of available memory with a low CPU load, and it stopped Mirai at spawn. eBPF syscall sensors such as ebpH and the Drexel router sensor cost less than a microsecond per syscall on x86 workstations, but they need modern kernels. ptrace/strace, the collector used to build our dataset, can slow traced processes by more than 100x, so it is unsuitable as an always-on production collector.

### Cited Findings

**Architecture A: HADES-IoT (LKM, execve whitelist). Breitenbacher, Homoliak, Aung, Tippenhauer, Elovici. Published at AsiaCCS 2019, extended version on arXiv:1905.01027.**
- Pipeline (text drawing, based on Figs. 3 and 4 of the paper):
  ```
  [Kernel space, on device]
  execve() syscall --> syscall-table hook (LKM intercepting function)
        --> SHA256(binary [+context]) --> hash-table whitelist lookup O(1)
        --> match?  yes: call original execve
                    no : block execution (process never runs) --> notify reporting app
  [User space, on device] reporting/remote-control app (TCP port, authenticated with hash chain)
        --> owner alert, commands: stop/start/profile/protect
  ```
  — [HADES-IoT arXiv:1905.01027](https://arxiv.org/abs/1905.01027)
- Data source: only `execve` (process spawning), plus `kill` interception for self-protection. It has a profiling mode, where the whitelist is built from observed execve calls including a reboot (about 1 hour of profiling was enough on every device), and an enforcing mode. Whitelist IDs are SHA256 digests of the binaries, with extra context for BusyBox and insmod. — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)
- Language and placement: a C kernel module that is precompiled per device against the matching kernel version and config. It is tamper-resistant: it keeps its binary and the init script in memory, gates insmod/rmmod, and intercepts the kill syscall. — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)
- Hardware tested (Table 1): ASUS RT-N16 (MIPS, kernel 2.6.15, 128 MB RAM), ASUS RT-N56U (MIPSel, 2.6.21), Cisco Linksys E4200 (MIPSel, 64 MB RAM, 18.63 MB free), D-Link DCS-942L (MIPSel), SimpleHome XCS7-1001 IP camera (ARM, 32 MB RAM, 1.90 MB free), and Provision PT-737E cameras (ARM, kernels 3.0.8 and 3.4.35). — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)
- Cross-architecture build: the module was precompiled with a generic public Linux kernel and toolchain for every tested device, which means even owners of legacy devices can deploy it. Some devices needed specific config fixes (preemption mode read from /proc/version, `CONFIG_ARM_UNWIND` disabled, `CONFIG_FS_POSIX_ACL`), and the compiler had to optimize for performance rather than size. Binary size and memory varied by device because different cross-compilers were used. — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)
- Overhead: about 5.5% of available memory on average and a low CPU load. CPU load rises on devices that periodically spawn hundreds of processes, and on some devices during user interaction with the web GUI. — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)
- Detection: 100% detection and prevention of real attacks, including Mirai (telnet with default credentials), IoTReaper, VPNFilter and CVE-based exploits. The Mirai binary was "terminated upon its spawning". — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)
- Updates: a firmware update requires stopping HADES-IoT, re-profiling and then re-enabling protect mode through authenticated remote commands. — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)

**Architecture B: ebpH (eBPF, per-executable syscall profiles). William Findlay, Carleton University, honours thesis (2020), supervised by A. Somayaji.**
- Pipeline:
  ```
  [Kernel, eBPF]  sys_enter/sys_exit tracepoints (all syscalls) + scheduler tracepoints/kprobes
        --> per-process syscall sequence --> lookahead-pair table u8 flags[SYSCALLS][SYSCALLS] per executable (window 9)
        --> anomaly if a new pair appears after the profile is "normal"
  [User space] ebphd daemon (Python3 + bcc) polls perf buffers, saves/loads profiles, logs to /var/log/ebpH
        <--> CLI tools (ebph-admin, ebph-ps) over UNIX socket /var/run/ebph.sock
  ```
  — [Findlay, ebpH thesis (PDF)](https://www.cisl.carleton.ca/~will/written/coursework/undergrad-ebpH-thesis.pdf)
- Response: the original pH delayed system calls (homeostasis). The ebpH prototype does not yet delay syscalls; it detects and logs only. — [ebpH thesis](https://www.cisl.carleton.ca/~will/written/coursework/undergrad-ebpH-thesis.pdf)
- Overhead, measured on an x86 workstation ("bronte", 16 logical cores), not IoT hardware: less than 1 µs added per simple syscall, about 5 µs (about 2.7%) on process creation, 1.25 to 1.7 µs on pipe and UNIX-socket IPC, and about 10.6% on system time during a Linux kernel compile (against 38% for the original pH). — [ebpH thesis](https://www.cisl.carleton.ca/~will/written/coursework/undergrad-ebpH-thesis.pdf)
- Requirements: the current repository targets Linux 5.8+ with BPF LSM and BTF. — [ebpH GitHub (willfindlay/ebpH)](https://github.com/willfindlay/ebpH); see also [Findlay, BPF security paper](https://cisl.carleton.ca/~will/written/findlay20bpfsec.pdf)

**Architecture C: eBPF syscall and packet sensor on a home router with a BERT anomaly detector. Carter, Mancoridis, Protopapas, Mitchell, Lilley (Drexel/Harvard), arXiv:2601.00783 (Jan 2026).**
- Pipeline:
  ```
  [Router kernel] custom eBPF sensor "SkyShark": syscall tracepoints/kprobes (args, PID, metadata only;
                  in-kernel filtering + aggregation) + TC/socket-layer eBPF for packets (PID-attributed)
        --> ring buffer --> user space
  [Pipeline] tokenize syscalls / packet-abstraction language --> sys2vec / net2vec (Word2Vec-style, 64-d)
        --> BERT encoder (HuggingFace BertModel, 768-d, contrastive augmented learning), windows of 100 tokens
        --> Isolation Forest anomaly score --> EMA smoothing --> online alert
  ```
  — [arXiv:2601.00783](https://arxiv.org/abs/2601.00783)
- Testbed: the "IoTOwl" consumer-grade home router serves as the gateway for a PurpleAir sensor, a pulse oximeter (BLE), a Hue bulb (Zigbee), a Google Home, a phone and a laptop. A cloud Grafana dashboard is used only for visualization. — [arXiv:2601.00783](https://arxiv.org/abs/2601.00783)
- Why eBPF over ftrace: eBPF filters in the kernel and streams through low-overhead ring buffers, which gives "cleaner, lower-overhead data" than repurposing ftrace. — [arXiv:2601.00783](https://arxiv.org/abs/2601.00783)

**ptrace/strace (the dataset's collector).**
- ptrace stops the traced process twice per syscall (entry and exit), with context switches to the tracer each time. In a worst-case `dd` test, `strace -eaccept` slowed throughput 442x (0.10 s rose to 45.96 s), even though `accept()` was never called. The strace man page warns that "A traced process runs slowly". — [Brendan Gregg, "strace Wow Much Syscall" (2014)](https://www.brendangregg.com/blog/2014-05-11/strace-wow-much-syscall.html)
- HADES-IoT reports that manufacturers do not enable SELinux, auditd or ACLs on IoT devices, "mainly due to performance reasons". It also rejected libc hooking because devices use different libc implementations. — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)

**eBPF availability on OpenWrt/MIPS.**
- MIPS32 eBPF JIT was added in Linux 5.1 and reverted in 5.5. OpenWrt restored the MIPS32 cBPF JIT on its 5.4 kernel. — [OpenWrt commit (lede-commits, July 2020)](https://lists.infradead.org/pipermail/lede-commits/2020-July/007346.html)
- A 2019 LKML thread found that MIPS kernels could be built with `CONFIG_BPF_SYSCALL=y` but with neither a JIT nor an interpreter, and a fix was applied to mips-fixes. — [LKML: MIPS eBPF JIT pre-32R2](https://lkml.iu.edu/hypermail/linux/kernel/1912.0/04415.html)
- A FOSDEM 2026 talk reports that eBPF verifier constraints, helper availability, JIT maturity and overhead differ across RISC architectures, including ARM64. — [FOSDEM 2026: eBPF Observability on RISC](https://fosdem.org/2026/schedule/event/8SRBCB-ebpf_observability_on_risc_what_works_what_breaks_and_how_to_test_it/)

### Inferences
- For a QEMU OpenWrt guest, the realistic syscall collectors are: (1) a custom LKM that hooks a few syscalls, as HADES-IoT does; (2) eBPF tracepoints, but only if the OpenWrt kernel is 5.x+ with `CONFIG_BPF_SYSCALL`, kprobes and tracepoints enabled, which is easier on ARM (armvirt/armsr) than on MIPS (malta) because of JIT history; (3) strace/ptrace on only the suspicious PIDs, or for short sampling windows, which keeps the dataset's feature semantics but costs heavily per traced syscall.
- Because CIC-YNU-IoTMal features were built from strace windows of 20 syscalls, any in-kernel collector (LKM or eBPF) must reproduce the same window and count semantics, or the model must be retrained on data from that collector.

### Gaps
- I found no independent published benchmark of Falco or Tetragon on Raspberry Pi or OpenWrt hardware. Vendor statements claim low overhead but give no IoT numbers. — [Isovalent Tetragon](https://isovalent.com/tetragon); [groundcover overview noting that eBPF overhead varies by orders of magnitude](https://www.groundcover.com/guides/ebpf-monitoring-performance-overhead)
- ebpH overhead was measured only on x86. I found no ARM/MIPS measurement.
- For the Drexel router paper, my text extraction did not settle the router's CPU architecture or whether BERT inference runs on the router or on a separate host. Treat its "on-device" status as unconfirmed.
- I found no paper that runs an auditd-based IDS on IoT hardware.

---

## Q2. Lightweight on-device ML detectors using resource metrics or syscalls with tree models or tiny NNs: measured latency and RAM

### Takeaway
Two measured on-device ML pipelines are relevant. UZH's ElectroSense framework on a Raspberry Pi 4 uses perf kernel-event counters and a Random Forest: monitoring takes 1-4% of one core and 6.14 MB, each vector takes 0.0427 s, but the model takes 89.55 MB in Python. The hardware-aware IDS on a Raspberry Pi 3 B+ runs a LightGBM of 75 KB flash and about 1.13 KB RAM in 27 ms, with feature extraction under 1 ms. Tree boosting (LightGBM/XGBoost) consistently beats Random Forest and CNN on latency and energy per inference.

### Cited Findings

**Architecture D: UZH/Murcia behavioural-fingerprinting and MTD framework on an IoT spectrum sensor (Raspberry Pi 4). von der Assen, Huertas Celdrán, Sánchez Sánchez, Cedeño, Bovet, Martínez Pérez, Stiller, arXiv:2210.07719 (2022).**
- Pipeline (Fig. 2 of the paper):
  ```
  [RPi4 device] Data Acquisition: Linux `perf` kernel-event counters (CPU, memory, network, file system,
               scheduler, drivers, random numbers) every 5 s
        --> Data Processing: feature extraction + labelling (min-max scaling)
        --> Behaviour Detection: supervised RF classifier (normal vs Bashlite C&C, ransomware, rootkits, backdoors)
        --> MTD Decision (reactive: per detected class; proactive: time-based policies)
        --> MTD Enforcement: IP-address shuffling (vs C&C botnets), file-format/honeypot + kill encrypting process,
            library sanitation (/etc/ld.so.preload), data hiding
  ```
  — [arXiv:2210.07719](https://arxiv.org/abs/2210.07719)
- Hardware: an ElectroSense sensor on a Raspberry Pi 4 (1.5 GHz CPU, 3.7 GB RAM). Malware tested: Bashlite (botnet), a ransomware PoC, Beurk and Bdvl (rootkits), and TheTick, a Python backdoor and an httpBackdoor (backdoors). — [arXiv:2210.07719](https://arxiv.org/abs/2210.07719)
- Monitoring cost (Table II): 5 s monitoring plus 5.21 s processing, 1-4% CPU, 6.14 MB memory, 6.98 kB storage per vector. The full loop takes about 10 s, which the authors describe as "acceptable … for early malware detection". — [arXiv:2210.07719](https://arxiv.org/abs/2210.07719)
- Model: RF and XGB both reached an average F1 of 0.98. RF was chosen for deployment. Training on the RPi4 takes 39.46 s on one core. Preprocessing and evaluating one vector takes 0.0427 s, and the model needs 89.55 MB of memory. — [arXiv:2210.07719](https://arxiv.org/abs/2210.07719)
- Response example: the ransomware MTD monitors per-process CPU, filters out whitelisted processes and kills any process whose open-file count exceeds a threshold. Mitigation times ranged from 12 to 112 s depending on the behaviour (Table IV). — [arXiv:2210.07719](https://arxiv.org/abs/2210.07719)
- Related syscall dataset from the same group: MalwSpecSys contains syscalls of an ElectroSense sensor on a Raspberry Pi 3 infected sequentially with Bashlite, TheTick, Bdvl and a ransomware PoC (DOI 10.21227/nvmb-eg69). — [IEEE DataPort: MalwSpecSys](https://ieee-dataport.org/documents/malwspecsys-dataset-containing-syscalls-iot-spectrum-sensor-affected-heterogeneous)
- A journal version (Int. J. Information Security 22(3):541–561, 2023) uses kernel-event behavioural fingerprinting with ML to detect botnets, rootkits, backdoors, ransomware and cryptojackers on real sensors. I saw only the abstract or listing. — [UZH CSG publication listing](https://www.csg.uzh.ch/publications/details.php?id=1766)

**Architecture E: hardware-aware tree and 1D-CNN IDS on a Raspberry Pi 3 B+. Diab, Chehade, Ragusa, Gastaldo, Zunino, Baghdadi, Rizk, arXiv:2512.02272 (Dec 2025).**
- Pipeline:
  ```
  [RPi3 B+ gateway, Cortex-A53 1.4 GHz, 1 GB] packet sniffing --> flow aggregation --> feature extraction (0.93 ms)
        --> tree model (LightGBM/XGBoost/RF, default inference formats) or HW-NAS 1D-CNN (float32, no quantization)
        --> class label (benign / 5 attack groups)
  ```
  Model selection is a constrained optimization over flash, peak RAM and operation counts: a constrained grid search for trees and HW-NAS for CNNs. — [arXiv:2512.02272](https://arxiv.org/abs/2512.02272)
- Footprints: LightGBM 95.3% accuracy with 74.93 KB flash, 1.13 KB RAM and about 1.2 K operations. XGBoost 266.59 KB flash and 4.27 K operations. RF has higher RAM (4.61 KB). CNN 97.2% accuracy with 190 KB flash, 6.89 KB RAM and 838.89 K FLOPs. — [arXiv:2512.02272](https://arxiv.org/abs/2512.02272)
- Measured on-device latency and energy per prediction (Table VII):

  | Model | Latency | Energy |
  |---|---|---|
  | RF | 70 ms | 22.75 mJ |
  | LightGBM | 27 ms | 6.75 mJ |
  | XGBoost | 22 ms | 5.50 mJ |
  | CNN | 300 ms | 82.5 mJ |

  The authors attribute RF's higher cost to less efficient memory access during tree traversal. — [arXiv:2512.02272](https://arxiv.org/abs/2512.02272)
- Caveat: this is a network-flow IDS on Edge-IIoTset, not syscall-based malware detection. It is used here as evidence for tree-model cost on ARM.

**Converting trees to C/C++.**
- emlearn generates C code for tree ensembles in two modes. "Inline" emits if/else code with no header dependency and is generally expected to be fastest. "Loadable" uses a data structure. — [emlearn docs: tree-based models](https://emlearn.readthedocs.io/en/latest/tree_based_models.html)
- emlearn-micropython reports inference times down to about 100 µs and RAM and flash under 2 kB each. These are project-stated best cases, not independent benchmarks. — [emlearn-micropython README](https://emlearn-micropython.readthedocs.io/en/stable/_sources/source/README.md.txt)

### Inferences
- Architecture D shows that Python plus scikit-learn on the device works on an RPi4, but it costs about 90 MB of RAM. That will not fit a typical OpenWrt QEMU guest (64-256 MB) or real routers like those in HADES-IoT (18 MB free on the E4200). Exporting the LightGBM model to C (emlearn, m2cgen, treelite or LightGBM's own `convert_model` C++ codegen) and compiling it with a static musl toolchain is how this project should implement "inference improved by C/C++".
- The latency gap between RF (70 ms) and LightGBM (27 ms) on the Pi 3 supports keeping LightGBM. Cutting from 1147 features to a few dozen (the top features by SHAP) would shrink the code and the collection cost much more than changing the model would.

### Gaps
- I found no published measurement of a syscall-count (Call_<syscall>) tree model running inside an OpenWrt guest, on QEMU or real hardware.
- I found no published TFLite Micro or emlearn deployment for Linux IoT malware specifically. Those works target MCU sensor tasks.

---

## Q3. Response actions on the device (kill, alert to gateway, quarantine)

### Takeaway
Published host systems use three responses: preventing execution at `execve` (HADES-IoT), killing the offending process (UZH ransomware MTD), and network-level moving-target changes such as IP shuffling against C&C, plus an alert to the owner over an authenticated channel. pH-style syscall delays are a softer response that ebpH has not yet implemented.

### Cited Findings
- HADES-IoT: an unauthorized execve is never executed (the intercepting function returns without calling the original), it blocks unauthorized `kill` calls against protected services, and a reporting subsystem notifies the owner. — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)
- UZH framework: kills the encrypting process (ransomware), shuffles the IP address against botnet C&C, sanitizes `/etc/ld.so.preload` against LD_PRELOAD rootkits and hides data files. Responses are chosen by a policy engine, reactively from the classifier or proactively on a timer. — [arXiv:2210.07719](https://arxiv.org/abs/2210.07719)
- pH/ebpH: syscall delays proportional to recent anomalies (pH). ebpH logs only. — [ebpH thesis](https://www.cisl.carleton.ca/~will/written/coursework/undergrad-ebpH-thesis.pdf)
- Mirai itself kills competing processes and binds or kills services on ports such as 23, 22 and 80, which a defender must take into account: an on-device agent can be killed by the malware unless it is protected, for example as a kernel module. — [Impact of DoS attacks on resource-constrained IoT devices: Mirai study, arXiv:2104.09041](https://arxiv.org/abs/2104.09041); [Virus expeller vs Mirai, arXiv:1706.05779](https://arxiv.org/abs/1706.05779)

### Inferences
- For the project: alert first (syslog plus an HTTP or MQTT message to the gateway), then SIGKILL the PID that the windowed features are attributed to, with a whitelist of OpenWrt system daemons (procd, dropbear, uhttpd, netifd) to avoid self-DoS. Optionally add an iptables/nftables drop for the process's remote IPs as "quarantine". Self-protection matters because Mirai's killer module may target the detector.

### Gaps
- I found no paper measuring false-kill rates or the time to kill for ML-driven responses on OpenWrt.

---

## Q4. Model updates and multiple CPU architectures (cross-compilation)

### Takeaway
Published systems handle architecture diversity by cross-compiling per target. HADES-IoT showed that a generic kernel tree and public toolchains suffice, but per-device kernel config options matter. Updates are done by re-profiling (HADES-IoT) or by retraining and replacing the model file (UZH trains on the device itself).

### Cited Findings
- HADES-IoT LKMs must match the kernel version and config. The authors precompiled with a generic kernel and public toolchains for MIPS, MIPSel and ARM devices. The whitelist is updated by stop, re-profile and protect commands sent remotely with authentication. Their manufacturer deployment model (Fig. 5) integrates it into firmware with a seed and key at manufacture. — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)
- UZH: the model is trained on the RPi4 (39.46 s) and serialized (Python object to file), so updating means retraining or replacing the serialized model. — [arXiv:2210.07719](https://arxiv.org/abs/2210.07719)
- emlearn's "loadable" mode can load a model from a file at runtime, which allows a model update without recompiling. "Inline" mode needs a rebuild. — [emlearn docs](https://emlearn.readthedocs.io/en/latest/tree_based_models.html)

### Inferences
- In this project, a user-space detector avoids the HADES-IoT kernel-matching problem. The OpenWrt SDK per target (armvirt, malta-be/le, x86) builds one C binary per architecture. Shipping the model as a data file (thresholds, tree arrays) separate from the binary allows updates by `scp` or an HTTP fetch, with a signature check, without a rebuild.

### Gaps
- I found no published OTA model-update protocol specific to on-device IoT malware detectors.

---

## Q5. Architectures that specifically detect Mirai early on the device

### Takeaway
HADES-IoT is the clearest published host-side early Mirai stopper: it blocks the Mirai binary at `execve`, before scanning or attacks begin. Most other "early Mirai detection" work is network-based, at a gateway or ISP, and some authors explicitly argue against host-based IoT detection because it is hard to deploy.

### Cited Findings
- HADES-IoT blocked Mirai (telnet with default credentials) on spawn. — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)
- UZH detected Bashlite, a Mirai relative, from perf counters on an RPi4 with RF/XGB at an average F1 of 0.98 (per-class detail is in the paper's confusion matrix). — [arXiv:2210.07719](https://arxiv.org/abs/2210.07719)
- Network-side early detection of Mirai-like bots by sub-sampled scanning traffic exists, and its authors favour network-based over host-based detection. — [Kumar & Lim, arXiv:1901.04805](https://arxiv.org/abs/1901.04805); [EDIMA, arXiv:1906.09715](https://arxiv.org/abs/1906.09715)
- N-BaIoT argues that host-based detection is less realistic for IoT because vendors cannot be relied on to install agents. — [Meidan et al., arXiv:1805.03409](https://arxiv.org/abs/1805.03409)

### Inferences
- Candidate architecture for the project, combining A, D and E (a proposal, not a published system):
  ```
  [OpenWrt guest, QEMU ARM/MIPS]
   (1) Collector: per-PID syscall counts via eBPF tracepoint or small LKM (fallback: strace -c on sampled PIDs)
       + /proc/stat, /proc/meminfo, /proc/net/dev every 1 s (replaces sar)
   (2) Feature extractor (C): sliding window of 20 syscalls -> Call_<syscall> counts; 1 s resource deltas;
       only the top-K SHAP features of the LightGBM
   (3) Model (C): LightGBM exported to C (emlearn/m2cgen/lgbm convert_model), static musl binary per arch
   (4) Decision: score > threshold for N consecutive windows -> alert JSON to gateway; SIGKILL PID (whitelist
       OpenWrt daemons); optional nftables drop
   [Host/gateway] receives alerts, computes SHAP offline for the flagged window, pushes signed model updates
  ```
  It can be compared against an execve-whitelist baseline (HADES-IoT-style), which catches Mirai at drop time but cannot detect fileless or whitelisted-binary abuse.

### Gaps
- I found no published on-device Mirai detector that uses syscall-count ML inside OpenWrt and reports latency. This appears to be a genuine gap the project can fill.
