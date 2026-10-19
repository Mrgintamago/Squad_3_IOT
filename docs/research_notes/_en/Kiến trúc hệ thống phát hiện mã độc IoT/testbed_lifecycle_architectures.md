# Architectures of Emulated IoT Malware-Detection Testbeds and the End-to-End ML Lifecycle (thesis demo scope)

Context: Vietnamese graduation project. LightGBM model (1147 features) trained on CIC-YNU-IoTMal 2026 to detect Mirai. Goal: run inference on a simulated QEMU ARM/MIPS OpenWrt device, with C/C++-accelerated inference and SHAP explanations. Safety rule: no live malware; replay dataset traces instead.

## Q1. UNBCIC/CIC-YNU-IoTMal-Sandbox: architecture, data flow, and whether it can be reused as the demo testbed

### Takeaway
The sandbox has three parts: a FastAPI+MongoDB manager, privileged Docker workers that each boot one QEMU VM per sample (ARM/MIPS/MIPSEL/x86), and a two-phase run (capture, then exfiltrate) that produces strace.log, sar.out, network.pcap and qemu.log. Its guest images, QEMU command lines and probe invocations can be reused directly as the "emulated device" for the demo. Its job is to detonate malware, though, and its VMs have internet access by default, so the demo should keep the VM/probe layer and replace "run the malware" with "run the detector and feed it replayed traces".

### Cited Findings
- Components: **sandbox-manager** (FastAPI and MongoDB: persistent task queue, hands tasks to workers, stores result archives); **sandbox-worker** (QEMU node: claims a task, detects ELF arch, boots a matching VM, runs the sample, returns a zip); **docker-compose.yml** (MongoDB, manager on port 8011, one worker by default). — [UNBCIC/CIC-YNU-IoTMal-Sandbox README](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox)
- Data flow: samples are queued via `/init-queue` (bulk scan of a read-only `/malware` mount) or `/submit-file`. The worker polls, claims a task, then runs Phase 1 (boot VM, configure network, run the sample under strace/sar/tshark, shut down) and Phase 2 (reboot, copy strace.log and sar.out out, shut down). The zip is submitted to the manager and read back via `/status`, `/results`, `/results/{task_id}`. The two phases exist so that "log files written inside the VM are fully flushed to the virtual disk before collection." — [Sandbox README](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox)
- Outputs per sample: `strace.log` (full syscall trace), `sar.out` (CPU/memory/I/O sampled every 1 s), `network.pcap` (tap interface), `qemu.log`. — [Sandbox README](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox)
- Isolation: by default the VMs have live internet "by design". Workers are `privileged` containers that bridge a tap interface onto the `192.168.40.0/24` container network. Known limitation: malware can reach other containers on `sandboxnet`. Setting `ALLOW_VM_INTERNET=false` adds iptables FORWARD rules (allow tap0 to worker IP, drop the rest), and the pcap then "will only contain connection attempts, not responses". Licence: Apache-2.0. — [Sandbox README](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox)
- Worker layout: per-arch folders `ARM/ MIPS/ MIPSEL/ x86/`, each with `image.zip` containing a kernel (`zImage` / `vmlinux`) and `root.ext4`. Entry points: `poller.py` (pull mode), `server.py` (push-mode FastAPI, also serves the guest's file download and log upload endpoints), `run.sh`. QEMU automation is in `service/analysis.py`. Host needs tshark, sar, tunctl. — [sandbox-worker README](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox/tree/main/sandbox-worker)
- Exact QEMU invocations (`ARCH_CONFIGS` in analysis.py):
  - ARM: `qemu-system-arm -M virt-2.9 -kernel {kernel} -no-reboot -nographic -device virtio-net-pci,netdev=net1 -netdev tap,id=net1,ifname=tap0,script=no,downscript=no -drive file={rootfs},if=virtio,format=raw -append "root=/dev/vda"`
  - MIPS: `qemu-system-mips -M malta -kernel {kernel} -hda {rootfs} -append "root=/dev/sda" -nographic -no-reboot -device pcnet,netdev=net0 -netdev tap,...`
  - MIPSEL/x86: `qemu-system-mipsel|i386 -m 512 -kernel ... -hda ...`, pcnet NIC on a tap.
  - Boot timeouts: ARM 100 s, MIPS 30 s, MIPSEL 30 s, x86 20 s.
  - Guest probes: `strace -f -tt -T -y -yy -s 2048 -o /strace.log ./exec` and `sar -o sar.out 1`. Host probe: `tshark -i tap0 -w network.pcap`.
  - The sample is pulled into the guest with curl from `http://{worker_ip}:{port}/get-task/{id}/file`.
  - Source: [analysis.py](https://raw.githubusercontent.com/UNBCIC/CIC-YNU-IoTMal-Sandbox/main/sandbox-worker/service/analysis.py)
- The dataset page says the sandbox "runs malware binaries in QEMU virtual machines running OpenWrt". It lists ARM, MIPS, MIPSEL and x86, about 10,000 IoTPOT samples, and LLM-generated benign samples. Families: Mirai, Bashlite/Gafgyt, DarkNexus, Rudedevil, Agent, Generic, Tsunami. Data ships as processed .parquet per arch: PCAP has 40 features; SAR/STRACE has 461 (ARM), 392 (MIPS/MIPSEL) or 409 (x86) features. — [CIC-YNU-IoTMal 2026 dataset page](https://unb.ca/cic/datasets/ynu-iot-2026.html)
- Inconsistencies on the dataset page: it mentions "eight malware types" but names only seven; it says PCAPs are provided while the FAQ says raw PCAPs are not; and the FAQ appears to describe a different dataset. — [Dataset page](https://unb.ca/cic/datasets/ynu-iot-2026.html)
- A Research Square preprint on the dataset (20,273 binaries; PCAP plus 1 s SAR plus STRACE) reports that a row-level random split leaks between train and test, and that under a per-binary split 15.8% of attack binaries go undetected. — [Research Square rs-10427932](https://www.researchsquare.com/article/rs-10427932)

### Inferences
- **Reuse plan (recommended):** keep the per-arch `image.zip` (kernel + root.ext4), the QEMU command lines, and the tap/tshark/sar plumbing. Change the "payload" from a malware ELF to (a) the cross-compiled detector binary plus (b) a replay-feeder that streams pre-extracted feature windows (or raw strace/sar lines) from the dataset. The two-phase "boot → run → reboot → exfiltrate logs" pattern can be reused to collect the detector's own latency/CPU logs. The manager/MongoDB queue is optional for a demo; a single shell script or `poller.py` invocation is enough.
- Run with `ALLOW_VM_INTERNET=false`, or better, no bridge at all (QEMU `-netdev user` with no outbound access, or a host-only tap). No malware runs, but this still removes the "internet by design" default.
- Neither README nor analysis.py names OpenWrt; only the dataset page does. The ARM `virt` machine with a `zImage` and `root.ext4` on virtio, and MIPS `malta` with `vmlinux`, match how OpenWrt's armvirt/malta targets are booted (see Q3), which supports the OpenWrt claim. This is an inference, not a confirmed fact.
- Feature-parity risk: the dataset's features are computed from strace/sar logs *offline*. The on-device detector must reproduce the same feature extraction (window size, aggregation) in C, or else consume pre-extracted feature rows. For a demo, replaying pre-extracted parquet rows is the lowest-risk path. Raw-log replay plus on-device feature extraction is the "real-time" stretch goal.

### Gaps
- `analysis_duration` and `post_analysis_wait` values are in settings and were not visible, so per-sample run length is unknown. Per-window feature-extraction code (how parquet rows were derived from strace/sar) was not found in the sandbox repo.
- The OpenWrt version and guest image provenance are not documented.

## Q2. Published IoT security testbeds (QEMU/Docker/GNS3/Mininet) with emulated Mirai, and their architectures

### Takeaway
Gotham (IEEE TDSC 2023) is the most complete open reference. It uses GNS3 for the network, Docker for IoT nodes, attackers and servers, QEMU for routers, and a Mirai botnet compiled from the public source and patched for a closed lab. Lighter options: IoT-Flock (benign/attack MQTT/CoAP traffic generator), Mininet-IoT / Mininet-WiFi (lightweight network emulation), and IoTGemini (GAN-based synthetic device traffic). All of them still execute or synthesise attacks; none is a pure replay of a sandbox dataset.

### Cited Findings
- **Gotham testbed** (Sáez-de-Cámara et al., IEEE TDSC, published online 22 Feb 2023, doi 10.1109/TDSC.2023.3247166):
  - Scenario: 100 emulated devices (MQTT, CoAP, RTSP), 30 switches, 10 routers, three threat actors, covering the full Mirai lifecycle plus DoS, scanning and IoT-protocol attacks. — [arXiv 2207.13981](https://arxiv.org/abs/2207.13981)
  - Implementation: GNS3 manages the network layer. "QEMU VMs to emulate routers and Docker containers to emulate all the IoT nodes, attackers, servers and switches."
  - Pipeline: **template creation engine** (builds Dockerfiles and VM images into GNS3 appliance templates) → **topology builder** (instantiates nodes and links through the GNS3 REST API) → **scenario generator** (starts nodes in order, sets CPU/memory quotas and bandwidth limits, starts/stops packet captures on links).
  - GNS3 only limits CPU/RAM for QEMU nodes, so Gotham calls the Docker API to constrain containers. — [Gotham paper PDF](https://arxiv.org/pdf/2207.13981)
  - Design choice: Docker was chosen over Mininet because Mininet hosts share a filesystem and Mininet "can impose CPU resource constraints… [but] memory constraints are not supported". With real malware, Docker gives "more comprehensive isolation". — [Gotham PDF](https://arxiv.org/pdf/2207.13981)
  - Mirai nodes: bot, C&C (with MySQL), scan listener, loader (downloader binaries for 9 architectures), and an HTTP download server. These are built from the published Mirai source with these patches: (i) hardcoded DNS 8.8.8.8 replaced with the lab DNS; (ii) loader address changed to a lab address; (iii) debug-mode directives removed so scanning and attacks work while logging; (iv) random-IP generator patched to the testbed ranges. The platform "can be entirely isolated from the network and thus prevent the possible propagation of attacks". — [Gotham PDF](https://arxiv.org/pdf/2207.13981)
  - The paper suggests node CPU and memory usage as additional measurements. — [Gotham PDF](https://arxiv.org/pdf/2207.13981)
  - Code: [github.com/xsaga/gotham-iot-testbed](https://github.com/xsaga/gotham-iot-testbed) (cited as ref [20] in the paper).
- A review of P2P botnet emulation testbeds notes that Gotham is isolated from the internet but criticises reproducibility because of inadequate documentation. — [BEEI review](https://beei.org/index.php/EEI/article/download/8654/4227)
- **Kumar & Lim, "A Secure Contained Testbed for Analyzing IoT Botnets"** (TRIDENTCOM 2018): DETERlab-based, with DHCP/DNS services, a Mirai CnC and scanListen/loader servers, "built in a secure contained environment". — [arXiv 1906.07175](https://arxiv.org/abs/1906.07175)
- Kumar & Lim, "Early Detection of Mirai-Like IoT Bots in Large-Scale Networks": uses an isolated computing cluster and is described as a controlled testbed emulating real Mirai behaviour. — [arXiv 1901.04805](https://arxiv.org/pdf/1901.04805)
- **IoT-Flock** (Ghazanfar, Hussain et al., 2020): open-source IoT traffic generator for MQTT and CoAP. It builds use cases from custom devices, generates normal and malicious traffic on a real network, has GUI and console modes, and imports/exports XML use cases. Code: ThingzDefense/IoT-Flock. — [arXiv 2004.00844](https://arxiv.org/abs/2004.00844); later use in [Springer SN Comp. Sci. 2024](https://link.springer.com/article/10.1007/s42979-024-02830-4)
- **IoTGemini** (Li, Li et al., IEEE TMC 2024): a Device Modeling Module profiles device functions; a Traffic Generation Module uses a Packet-Sequence GAN (PS-GAN) to produce traffic that matches per-packet fields and packet ordering. Evaluated on a real IoT testbed. — [NSF PAR record](https://par.nsf.gov/biblio/10525943-iotgemini-modeling-iot-network-behaviors-synthetic-traffic-generation)
- **Mininet-IoT** (Setiawan et al., IoTaIS 2020): extends Mininet with virtualised IoT devices and 802.15.4 drivers; reports >15% average packet loss for 6LoWPAN under ONOS SDN. **Mininet-WiFi 6LoWPAN framework** (Buzura et al., AQTR 2022) is proposed as a base for security work. No paper using Mininet-IoT specifically for IDS evaluation was found. — [CPS-VO listing](https://archive.cps-vo.org/taxonomy/term/17916)
- DDoSim (ns-3 plus Docker) emulates IoT botnets, but its validation focuses on a memory-error botnet, not Mirai. — [ResearchGate](https://www.researchgate.net/publication/373033558_Creating_a_Large-scale_Memory_Error_IoT_Botnet_Using_NS3DockerEmulator)

### Inferences
- **Architecture B, "emulated IoT network" (Gotham-style), adapted for no live malware:**
  ```
  [GNS3 / docker-compose host]
   ├─ IoT node containers (benign MQTT/CoAP: IoT-Flock)
   ├─ QEMU OpenWrt "gateway" VM ── runs detector (C lib) + feature extractor
   ├─ "attacker" container ── tcpreplay of Mirai pcap windows (no binary executed)
   └─ collector: tshark on links, sar/psutil, detector log → dashboard (SHAP on host)
   no uplink / no NAT to internet
  ```
  This shows a network-level demo. It only covers the PCAP feature family, because syscall/SAR features cannot be produced by replaying packets.
- Gotham's Mirai-patching approach is a reference for a supervised lab, but the project's safety rule (no real malware) rules out running it.

### Gaps
- No open testbed was found that combines OpenWrt-in-QEMU *and* on-device ML inference on syscall features. Our design would be novel and should be described as such.
- Gotham's code was not inspected in this session, beyond what the paper says about it.

## Q3. Trace-replay methods (network and syscall) for evaluating detectors without live malware

### Takeaway
Network traces can be replayed with the tcpreplay suite (timing-preserving or rate-controlled, with header rewriting into the lab address space). For syscall and resource traces no standard replay tool was found. The practical method is a small feeder that streams recorded strace/sar records, or pre-extracted feature windows, to the detector at original or accelerated timestamps. Detection latency is then measured from window arrival to decision.

### Cited Findings
- The tcpreplay suite (GPLv3) has these tools:
  - `tcpreplay`: replays pcaps onto the network at original timing, a target pps/Mbps, or line rate.
  - `tcprewrite` / `tcpreplay-edit`: rewrite L2–L4 headers (MAC/IP/ports/VLAN/checksums) to retarget a capture at a lab network.
  - `tcpprep`: client/server split.
  - `tcpliveplay`: replays a TCP session against a live server.
  - Plain tcpreplay is L2 send-only, without session state.
  - Source: [tcpreplay.appneta.com](https://tcpreplay.appneta.com/)
- The sandbox records strace with `-tt -T` (wall-clock timestamps and per-call durations) and sar at 1 s intervals. These timestamps allow time-faithful replay of syscall/resource streams. — [analysis.py](https://raw.githubusercontent.com/UNBCIC/CIC-YNU-IoTMal-Sandbox/main/sandbox-worker/service/analysis.py)
- The dataset is distributed as processed parquet feature rows per arch (STRACE/SAR/PCAP). — [Dataset page](https://unb.ca/cic/datasets/ynu-iot-2026.html)
- Prefer a per-binary split over a row-level split to avoid leakage. This matters for choosing which binaries' windows are replayed in the demo. — [Research Square rs-10427932](https://www.researchsquare.com/article/rs-10427932)

### Inferences
- **Architecture A, "trace-replay into the on-device detector" (recommended primary demo):**
  ```
  HOST (Windows/Linux)                         QEMU OpenWrt guest (ARM virt / MIPS malta)
  ┌──────────────────────────┐   virtio/tap   ┌───────────────────────────────────────┐
  │ replay_feeder.py          │ ─TCP/UDP/9p─▶ │ detectord (C, TL2cgen predictor.c)     │
  │  - reads held-out parquet │               │  - recv window → predict → log         │
  │    windows (per-binary    │ ◀── verdicts ─│  - timestamps t_recv, t_pred (clock_   │
  │    split, Mirai+benign)   │               │    gettime MONOTONIC)                  │
  │  - original or Nx speed   │               │ sar/top or /proc/self/status → RSS,CPU │
  │ dashboard + SHAP (Python) │               └───────────────────────────────────────┘
  └──────────────────────────┘   no internet (QEMU -netdev user,restrict=on or host-only tap)
  ```
  Metrics:
  - Per-window inference latency (t_pred − t_recv), as p50/p95/p99.
  - End-to-end detection latency: time from the first malicious window of a binary to the first alert.
  - Throughput (windows/s).
  - Peak RSS, binary size, and CPU% from the guest's `/proc`.
  - Accuracy/F1 on replayed windows, which should match offline results.
  - Note that QEMU TCG timing is not real hardware timing. Report latency as relative (Python vs C on the same emulated CPU), not as absolute device latency.
- **Variant A2, raw-log replay:** stream strace.log lines and sar samples with their original timestamps into an on-device C feature extractor that builds the same windowed features. This is more "real-time", but needs exact feature-parity tests against the parquet.
- **Architecture C, "sandbox-in-the-loop":** the UNBCIC sandbox flow (manager queue → worker → VM). The VM runs the detector alongside a *benign* workload or a trace-replay process, instead of a malware sample. The manager stores the detector's logs as results. This reuses the existing orchestration for batch evaluation over many held-out binaries.
- **Architecture D, "digital twin" (light):** the QEMU OpenWrt VM acts as the twin of a real router (same arch, kernel, BusyBox userland). Replayed traces approximate the live behaviour of that device. The project should present this as "emulated device twin" rather than claim a full digital twin.

### Gaps
- No published synthetic syscall-trace generator for IoT malware was found in this session.
- The exact tcpreplay loop/stats option names could not be verified (the man page URL had moved and returned 404).

## Q4. ML lifecycle for embedded deployment: train → export → cross-compile → validate

### Takeaway
For LightGBM, the standard route is: train in Python → save `model.txt` → load with Treelite → generate C with **TL2cgen** (`generate_c_code` / `export_srcpkg`) → cross-compile with an OpenWrt SDK toolchain per arch (ARM, MIPS BE/LE) → run on the QEMU guest. Then validate that the C predictions match LightGBM's `predict` on the same held-out rows. Alternatives: m2cgen (dependency-free C) or ONNX (onnxmltools to ONNX Runtime; heavier, and unlikely to fit MIPS OpenWrt).

### Cited Findings
- TL2cgen ("TreeLite 2 C GENerator") compiles decision-tree ensembles into C. Since Treelite 4.0, C code generation has moved from Treelite to TL2cgen; Treelite handles model loading. Treelite loads LightGBM with `treelite.Model.load("lightgbm_model.txt", model_format="lightgbm")`, or directly from a Booster. Migration: `model.compile(...)` → `tl2cgen.generate_c_code(model, ...)`. — [TL2cgen Treelite migration](https://tl2cgen.readthedocs.io/en/latest/_sources/treelite-migration.rst.txt)
- TL2cgen API:
  - `generate_c_code(model, dirpath)`
  - `export_lib(model, toolchain="gcc", libpath="./predictor.so")`
  - `export_srcpkg(model, toolchain="cmake", pkgpath="./archive.zip", libname="predictor")`: "Run `cmake` on the target machine". This is the path for cross-compiling.
  - `tl2cgen.Predictor` and `tl2cgen.DMatrix` load the compiled library from Python, which lets you test parity against LightGBM.
  - Source: [TL2cgen docs](https://tl2cgen.readthedocs.io/en/latest/_sources/index.rst.txt)
- m2cgen transpiles scikit-learn/XGBoost/LightGBM models into native code, including C, with zero runtime dependencies. — [m2cgen on PyPI](https://pypi.org/project/m2cgen/)
- ONNX route: load the LightGBM model → `onnxmltools.convert_lightgbm` with a declared `FloatTensorType` input (e.g. `target_opset=13`) → validate with `onnx`. — [Microsoft Fabric ONNX guide](https://learn.microsoft.com/fabric/data-science/onnx-overview); [IBM ONNX deploy docs](https://www.ibm.com/docs/SSYOK8/wsj/analyze-data/deploy-onnx-overview.html); [sklearn-onnx LightGBM pipeline example](https://onnx.ai/sklearn-onnx/auto_examples/plot_pipeline_lightgbm.html)
- OpenWrt in QEMU (official docs):
  - ARM (OpenWrt ≥23 uses `armsr`, which replaces `armvirt`): `qemu-system-aarch64 -M virt-8.2 -m 512 -nographic -kernel ... -drive file=...ext4-rootfs.img,if=virtio -append "root=/dev/vda rootwait"`.
  - MIPS `malta` has BE/LE 32/64-bit variants: `qemu-system-mips[el] -nographic -m 256 -kernel openwrt-malta-{be,le}-vmlinux-initramfs.elf`.
  - User-mode networking with `hostfwd` (e.g. 2222→22 for SSH/scp of the detector binary).
  - Source: [OpenWrt QEMU guide](https://openwrt.org/docs/guide-user/virtualization/qemu)

### Inferences
- **Architecture E, "ML lifecycle pipeline" (component view):**
  ```
  [1 Data] parquet (per-arch) → per-binary split → feature list (1147) frozen as features.json
  [2 Train] LightGBM (Python) → metrics, SHAP (TreeExplainer) → model.txt + features.json + metrics.json
  [3 Version] tag: model_v{N}, hash(model.txt), git commit, dataset split seed (DVC/MLflow optional; a manifest JSON suffices)
  [4 Export] treelite.Model.load(model.txt,"lightgbm") → tl2cgen.generate_c_code / export_srcpkg
  [5 Build] per arch: OpenWrt SDK cross-gcc (arm_cortex-a15/aarch64, mips_24kc, mipsel_24kc) → detectord_<arch>
  [6 Parity test] host: tl2cgen.Predictor vs lgb.predict on N held-out rows → assert max|Δp| < 1e-5, same labels;
                  guest: detectord on same CSV → diff outputs (catches endianness/float issues on MIPS BE)
  [7 Deploy] scp/9p into QEMU guest (or bake into root.ext4)
  [8 Evaluate] trace replay (Architecture A) → latency p50/p95, RSS, CPU, F1; compare Python-on-host vs C-on-guest
  [9 Explain] SHAP computed on host for flagged windows (SHAP stays off-device)
  ```
- Keep SHAP off-device. On-device, at most emit the top-k contributing features via LightGBM `pred_contrib` computed on the host for alerted windows.
- Big-endian MIPS makes parity testing on the guest (step 6) essential, especially if any binary model or feature file is loaded. Generated C with constants avoids most of this.
- ONNX Runtime/TFLite Micro: TFLite Micro targets neural nets on microcontrollers, and ONNX Runtime is heavy for a 256–512 MB OpenWrt MIPS guest. TL2cgen or m2cgen C is the natural fit for a tree model. This is reasoned from the tools' scope, not from a cited benchmark.

### Gaps
- No source found giving cross-compile instructions for TL2cgen output specifically (the docs only say "cmake on target"). The OpenWrt SDK toolchain usage was not fetched.
- No benchmark found for LightGBM C inference latency on QEMU-emulated MIPS/ARM. The project must measure it.
- TL2cgen options such as `quantize`, `annotate_branch` and `parallel_comp` were not verified in this session.

## Q5. Ethics and safety guidance for IoT malware in labs

### Takeaway
Established guidance (Rossow et al., "Prudent Practices", IEEE S&P 2012) asks malware experiments to meet transparency, realism, correctness and **safety**, and to document containment. Open IoT testbeds (Gotham, Kumar & Lim) isolate from the internet and patch Mirai's hardcoded addresses. The UNBCIC sandbox enables internet by default, so it must be locked down if reused. The project's choice to replay traces avoids most of these risks and is the defensible position for a thesis.

### Cited Findings
- Rossow et al. reviewed 36 papers (2006–2011) that executed malware, and proposed guidelines under four goals: transparency, realism, correctness, safety. 71% of the papers did not describe their security precautions. — [Prudent Practices PDF (UMD course copy)](https://www.cs.umd.edu/class/fall2022/cmsc614/papers/prudent-malware-experiments.pdf); [UTwente record](https://research.utwente.nl/en/publications/prudent-practices-for-designing-malware-experiments-status-quo-an/)
- Gotham: isolated from the internet; Mirai DNS, loader and IP-range code patched to stay inside the lab; Docker isolation chosen over Mininet because real malware is used. — [Gotham PDF](https://arxiv.org/pdf/2207.13981)
- UNBCIC sandbox: the README warns that VMs have live internet by design and should run only on an isolated research network. Malware can reach other containers on `sandboxnet`. `ALLOW_VM_INTERNET=false` adds iptables drop rules. — [Sandbox README](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox); [worker README](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox/tree/main/sandbox-worker)
- Kumar & Lim's Mirai testbed was "built in a secure contained environment" on DETERlab. — [arXiv 1906.07175](https://arxiv.org/abs/1906.07175)

### Inferences
- Demo safety checklist:
  1. No malware binaries on the demo machine; only parquet/CSV feature windows (and optionally pcaps) are shipped.
  2. QEMU guest uses `-netdev user` with `restrict=on`, or a host-only tap with no NAT.
  3. If pcaps are replayed with tcpreplay, send only onto an isolated bridge or veth with no route out, after rewriting IPs with tcprewrite to a private range.
  4. If the UNBCIC sandbox is run at all, use `ALLOW_VM_INTERNET=false` on an offline host, unprivileged where possible.
  5. Document all of the above in the thesis "experimental safety" section, citing Rossow et al.
- Vietnamese legal or university ethics rules for malware handling were not researched (out of scope).

### Gaps
- The full text of the Rossow guidelines (specific containment rules) was not read; only the abstract-level summary was used.
- No IoT-specific ethics guideline (beyond testbed papers' own practices) was found in this session.
