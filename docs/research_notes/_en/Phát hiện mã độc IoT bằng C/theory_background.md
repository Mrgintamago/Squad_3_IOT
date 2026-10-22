# Theoretical background: ML-based IoT malware detection with XAI (CIC-YNU-IoTMal 2026)

Notes for the Vietnamese graduation thesis (đồ án tốt nghiệp). Only legal or open-access sources are used. "Fetched" means the page or PDF was opened and checked. "Canonical" means a standard reference cited by its official open URL, whose content was not re-read (verify the page numbers before final submission).

---

## Q1. CIC-YNU-IoTMal 2026: official page, collection setup, families, features, baselines

### Takeaway
The official UNB page describes a multi-architecture dataset (ARM, MIPS, MIPSEL, x86). Malware came from the YNU IoTPOT honeypot, and benign samples were generated with LLMs. Each sample was run in a QEMU/OpenWrt sandbox with three probes: tshark (PCAP), strace (STRACE) and sar (SAR). The page publishes per-architecture row and feature counts but **no baseline metrics**. The full paper was read on 2026-10-22 (the team has the PDF); the usable points are listed under "Paper" below.

### Cited Findings
- Official page: "CIC-YNU-IoTMal Dataset 2026" — [UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html) (fetched). Note: the URL slug is `ynu-iot-2026`, and `iotmal-2026.html` returns 404.
- Citation as given on the page: S. Dadkhah, O. D. Okey, S. A. Maret, Y.-W. Lo, A. Firouzi, R. Kuki, T. Sasaki, K. Yoshioka, T. Ban, S. Ozawa, A. A. Ghorbani, "CIC-YNU-IoTMal: A comprehensive multilayer dataset for static and dynamic analysis of IoT malware behavior," *Information Systems* (2026): 102722 — [UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html). The page lists no DOI. The DOI [10.1016/j.is.2026.102722](https://doi.org/10.1016/j.is.2026.102722) **was verified** (2026-10-22): doi.org redirects to Elsevier PII `S0306437926000360` ([ScienceDirect](https://www.sciencedirect.com/science/article/pii/S0306437926000360)). The paper is paywalled, so cite the DOI and use the UNB page as the open description.
- **Paper** (Information Systems 140 (2026) 102722; received 8 Mar 2026, available online 6 Apr 2026). Read in full; the PDF is **not** committed because of Elsevier copyright. Page numbers follow the PDF:
  - **Why these 4 architectures (p. 5):** samples come from IoTPOT, captured in 2023–2024 (Datasets E and F), covering several architectures "such as ARM, PowerPC, and MIPS". The authors keep only "four of the most prevalent architectures in IoT ecosystems: MIPS, MIPSEL, ARM, and x86-32". No statistics are given to back "most prevalent".
  - **Architecture filtering (p. 5; Algorithm 1 p. 10):** the `file` command and a Python script using `elftools` read the ELF header. Samples outside the 4 architectures are dropped.
  - **Why QEMU + OpenWrt (p. 7):** QEMU offers full-system emulation for many CPUs; OpenWrt "provides transparency, filesystem write access, and broad architectural support", so the setup can "closely approximate real-world IoT deployments". The paper does **not** test on real hardware and does not measure emulation-vs-hardware drift.
  - **Benign samples (p. 8):** GPT-4.1-mini writes pure C programs for OpenWrt, compiled with each architecture's OpenWrt toolchain, more than 3,000 programs per architecture. The prompt requires traffic to internal IPs (e.g. 172.50.0.1, 172.50.0.2, 192.168.1.1) and external domains (www.google.com, www.bing.com, example.com), disk activity, and only packages built into the firmware. Goal: benign programs also use resources and network, so models cannot separate classes by volume alone.
  - **Dropping failed runs (p. 8, §3.4.1):** a sample missing any of the 3 files is dropped. The first 5 strace lines are checked; errno 38 (ENOSYS), `-1 EFAULT` or `-1 EINTR` means the run is dropped.
  - **Windows (p. 9, §3.4.2):** strace uses a 20-call sliding window; each row counts each syscall among the 20 most recent calls; timestamps, arguments, return codes and durations are **discarded**. PCAP uses the CICIoT2023 `pcap2csv` tool (Neto et al., *Sensors* 23(13):5941, 2023, the paper's ref. [9]) with a 10-packet window, adding 36 features (control bits, max packet length, ...).
  - **Labels (p. 9):** families come from MalwareBazaar; benign files are labeled `Benign`.
  - **Not stated:** run duration per sample (the dataset suggests ~120 s), host hardware, number of parallel VMs, why the ARM image is OpenWrt 18.06 while the other three are 2025 snapshots.
  - **Future work (p. 18):** cross-architecture evaluation, resource-constraint mitigation, more samples and architectures. So the paper itself has no cross-architecture evaluation.
- Malware source: the IoTPOT honeypot. About 10,000 malware samples were collected and executed. Benign samples were generated with large language models. Partners: CIC (UNB), Yokohama National University, NICT Japan, Kobe University — [UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html).
- Sandbox: "CIC-YNU-IoTMal-Sandbox", an open-source framework that runs malware in QEMU VMs with OpenWrt. The architecture is detected automatically from the ELF header, and parallel workers each process one sample. Code: https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox. Data: https://cicresearch.ca/CICDataset/Yokohama/ — [UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html).
- Probes per sample: tshark on the virtual tap interface (PCAP), strace inside the VM with timestamps and durations (STRACE), and sar for CPU, memory and I/O at 1-second intervals (SAR) — [UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html).
- Families listed: Mirai, Bashlite (Gafgyt), DarkNexus, Rudedevil, Agent, Generic, Tsunami (seven). The contributions text says "eight malware types", which is an internal inconsistency. No per-family counts are given. "Unknown" labels are present and can be dropped — [UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html).
- Table 1 on the page (rows / features):

| Arch | PCAP rows (feat.) | SAR rows (feat.) | STRACE rows (feat.) |
|---|---|---|---|
| ARM | 737,651 (40) | 645,518 (461) | 645,518 (461) |
| MIPS | 870,017 (40) | 430,540 (392) | 430,540 (392) |
| MIPSEL | 1,104,016 (40) | 516,679 (392) | 516,679 (392) |
| x86 | 455,641 (40) | 529,212 (409) | 529,212 (409) |

  Source: [UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html). SAR and STRACE share the same row and feature counts per architecture, which suggests they are joined per time window.
- Files: one folder per architecture, each holding PCAP (parquet), SAR.parquet, STRACE.parquet and Readme.txt (descriptive statistics), plus a supplementary folder with sample-generation code — [UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html).
- The page's "contributions" section mentions static features (opcodes, API calls, CFGs), but no static files appear in the listing. The "Common questions" section contains unrelated text (PQC sessions, `ml_features.csv`), which looks like a copy-paste error on the page — [UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html).
- A related preprint on Research Square, "Evaluation Pitfalls and Multimodal Baselines for the [dataset] IoT Malware Dataset" (rs-10427932), was summarized by search as reporting 20,273 binaries across four architectures. It says a row-level random train/test split leaks information because windows of the same binary fall in both train and test. Under a per-binary split, 15.8% of attack binaries go undetected, rising to 87.1% for binaries with small network footprints, mostly dormant Mirai — [Research Square](https://www.researchsquare.com/article/rs-10427932). **Caveat:** the fetched page showed only the title, so these numbers come from a search-engine summary. The preprint is not peer reviewed.

### Inferences
- With sliding-window strace counts, use a grouped (per-binary/per-sample) split, e.g. `GroupKFold` or `GroupShuffleSplit`. A row-level split will inflate Accuracy/F1. This is the same "data snooping" pitfall described in Arp et al. (Q4/Q7).
- 10,000 malware vs. 20,273 binaries probably means about 10k malware plus about 10k benign LLM-generated binaries. This is not confirmed.

### Gaps
- The full paper is now available, but Table 5 (per-family counts) and Table 8 (baselines) are not yet transcribed here.
- The paper describes preprocessing in prose only; the log → parquet code is not published.

---

## Q2. IoT overview, malware families, infection vectors, recent statistics

### Takeaway
IoT botnets descend from the Gafgyt/BASHLITE line (Telnet brute force) and the Kaiten/Tsunami line (IRC C2). Mirai (2016) industrialized Telnet credential brute force and leaked its source code, which spawned many variants. Mozi (P2P/DHT) and DarkNexus (12 architectures) followed. Telemetry from 2025 still shows Mirai, Mozi and Gafgyt dominating, and record DDoS attacks come from IoT botnets (Aisuru, 29.7 Tbps).

### Cited Findings
**IoTPOT (the origin of the YNU malware feed)**
- Pa Pa, Suzuki, Yoshioka, Matsumoto, Kasama, Rossow, "IoTPOT: Analysing the Rise of IoT Compromises," USENIX WOOT '15. It reports a sharp rise in Telnet-based attacks on IoT devices from 2014. IoTPOT combines a low-interaction frontend with high-interaction backend sandboxes (IoTBOX) for multiple CPU architectures (ARM, MIPS, PPC…). It found at least 4 DDoS malware families targeting Telnet devices, one of which targets up to 9 CPU architectures — [USENIX WOOT'15](https://www.usenix.org/conference/woot15/workshop-program/presentation/pa); [author PDF](https://christian-rossow.de/publications/iotpot-woot2015.pdf). The journal version (IPSJ JIP 2016) says at least 5 families — [J-STAGE](https://www.jstage.jst.go.jp/article/ipsjjip/24/3/24_522/_article).
- A YNU summary reports 900,000 attacks from 150,000 IoT devices in April–July 2015 — [YNU Research PDF](https://www.ripo.ynu.ac.jp/topics/YNUResearch/YNUResearchen001_20161130.pdf).

**Mirai** (Antonakakis et al., USENIX Security 2017, pp. 1093–1110, open access) — [USENIX page](https://www.usenix.org/conference/usenixsecurity17/technical-sessions/presentation/antonakakis); [PDF](https://www.usenix.org/system/files/conference/usenixsecurity17/sec17-antonakakis.pdf) (fetched and text-extracted):
- Propagation: stateless TCP SYN scanning of pseudorandom IPv4 addresses on Telnet TCP/23 and TCP/2323, excluding a hard-coded IP blacklist. Brute-force login tries 10 credential pairs picked at random from a list of 62. A successful login is sent to a report server, and a separate loader infects the device.
- BASHLITE used 6 generic usernames and 14 passwords. Mirai's 62-pair dictionary largely subsumed this set and added router- and IoT-specific credentials. Mirai also added fast stateless scanning.
- Growth: about 65,000 devices in the first 20 hours. Steady state of 200,000–300,000 infections (September 2016), a peak of about 600,000 (end of November 2016), and about 100,000 by late February 2017. Brazil, Colombia and **Vietnam** accounted for 41.5% of infections (useful for a Vietnamese thesis).
- Timeline: Mirai surfaced on 01/08/2016. Krebs on Security was hit with more than 600 Gbps. OVH attacks began 18/09/2016. The source code was released on hackforums on 30/09/2016, which led to many competing variants. The Dyn attack was on 21/10/2016. A CWMP (TR-069) exploit variant hit Deutsche Telekom on 26/11/2016.

**Gafgyt/BASHLITE**: brute-forces default credentials on Linux devices (above), from the [Mirai paper](https://www.usenix.org/system/files/conference/usenixsecurity17/sec17-antonakakis.pdf). It is one of the two botnets in N-BaIoT — [arXiv 1805.03409](https://arxiv.org/abs/1805.03409).

**Tsunami/Kaiten**: an IRC-based DDoS bot with public source code that is widely reused. It supports SYN/ACK/UDP floods, a remote shell and self-update. A 2023 campaign spread it via dictionary attacks on Linux SSH servers — [AhnLab ASEC](https://asec.ahnlab.com/en/54647/). Trend Micro's ELF_KAITEN entry — [Trend Micro](https://trendmicro.com/vinfo/br/threat-encyclopedia/malware/elf_kaiten.sm).

**DarkNexus** (Bitdefender, 2020): the name comes from the UA string "dark_NeXus_Qbot/4.0". It reuses some Qbot and Mirai code, but its core modules are original. It is compiled for 12 CPU architectures, went through about 30 versions in 3 months, uses a process "threat scoring" to kill rival malware, and had at least 1,372 bots — [Bitdefender whitepaper (PDF)](https://www.bitdefender.com/files/News/CaseStudies/study/319/Bitdefender-PR-Whitepaper-DarkNexus-creat4349-en-EN-interactive.pdf); [SecurityWeek](https://www.securityweek.com/potent-darknexus-iot-botnet-emerges).

**Mozi** (P2P, DHT-based): IBM X-Force found Mozi made up about 90% of the IoT network traffic it observed between October 2019 and June 2020. IoT attack instances in that period were 400% higher than the previous two years combined. Mozi spread mainly by command injection — [IBM X-Force](https://www.ibm.com/think/x-force/botnet-attack-mozi-mozied-into-town).

**Recent statistics (vendor telemetry, cite as such)**
- Zscaler ThreatLabz 2025 Mobile, IoT & OT Threat Report (5 November 2025): Mirai is about 40% of blocked IoT-malware transactions, Mozi has overtaken Gafgyt for second place, and Mirai, Mozi and Gafgyt together are about 75% of IoT malicious payloads — [Zscaler press release](https://ir.zscaler.com/node/15351).
- Cloudflare 2025 Q3 DDoS report: a record 29.7 Tbps UDP carpet-bombing attack by the Aisuru IoT botnet (estimated 1–4 million infected hosts), 1,304 Aisuru hyper-volumetric attacks in Q3, and 8.3 million DDoS attacks blocked (+15% QoQ, +40% YoY) — [Cloudflare blog](https://blog.cloudflare.com/ddos-threat-report-2025-q3/).
- A "124% increase in IoT malware" figure is attributed to SonicWall's 2025 Cyber Threat Report. Aggregators disagree on whether it refers to 2024 or 2025 — [StationX aggregator](https://app.stationx.net/articles/iot-security-statistics). **Do not cite without checking the SonicWall original.**

### Inferences
- The IoT threat model is constrained devices, default credentials, many CPU architectures (cross-compiled ELF) and DDoS monetization. This motivates multi-architecture datasets and dynamic, sandbox-based features.

### Gaps
- No open primary source was fetched for Rudedevil or the "Agent"/"Generic" labels. These are likely AV-vendor generic labels (e.g. AVClass), which is an inference only.

---

## Q3. Survey of public IoT malware/intrusion datasets

### Takeaway
Most public IoT datasets are **network-only** (N-BaIoT, IoT-23, Bot-IoT, CICIoT2023, MedBIoT, CICIoV2024 for CAN bus). TON_IoT adds OS logs (Linux atop and Windows perfmon). CIC-YNU-IoTMal is distinct because it pairs **host-level (strace syscalls and sar resources) with network data across 4 CPU architectures** for real IoTPOT malware binaries.

### Cited Findings (comparison table)

| Dataset | Year | Type | Scale / content | Labels | Link |
|---|---|---|---|---|---|
| N-BaIoT (Meidan et al., IEEE Pervasive Computing) | 2018 | Network (stat. features) | 7,062,606 instances, 9 commercial IoT devices, about 115 features | benign plus 10 attacks from Mirai and BASHLITE | [UCI](https://archive.ics.uci.edu/dataset/442/detection+of+iot+botnet+attacks+n+baiot); [arXiv](https://arxiv.org/abs/1805.03409) |
| Bot-IoT (Koroniotis et al., FGCS 100:779-796) | 2019 | Network (simulated) | >72M records, 69.3 GB pcap, 16.7 GB CSV, 5% subset of about 3M | DDoS, DoS, OS/service scan, keylogging, data exfiltration | [UNSW](https://research.unsw.edu.au/projects/bot-iot-dataset); [arXiv](https://arxiv.org/abs/1811.00701) |
| IoT-23 (Garcia, Parmisano, Erquiaga) | 2020 (captures 2018–19) | Network (pcap and Zeek flows) | 23 captures (20 malicious, 3 benign), about 21 GB | Benign, C&C, DDoS, PartOfAHorizontalPortScan, Okiru, Torii, Mirai… | [Stratosphere](https://www.stratosphereips.org/datasets-iot23); DOI 10.5281/zenodo.4743746 |
| TON_IoT (Moustafa) | 2019–2021 | Hybrid: IoT telemetry, network, Linux/Windows OS logs | more than 10 sensors, pcap and Zeek, atop (Linux), perfmon (Windows) | DoS, DDoS, ransomware and more | [UNSW](https://research.unsw.edu.au/projects/toniot-datasets) |
| MedBIoT (Guerra-Manzanares et al., ICISSP) | 2020 | Network | 83 real and emulated devices, medium-sized network | Mirai, BashLite, Torii (infection, propagation, C&C) | [NAU](https://experts.nau.edu/en/publications/medbiot-generation-of-an-iot-botnet-dataset-in-a-medium-sized-iot/) |
| CICIoT2023 (Neto et al., Sensors 23(13):5941) | 2023 | Network | 105 devices, 33 attacks | 7 classes: DDoS, DoS, Recon, Web, BruteForce, Spoofing, Mirai | [UNB](https://www.unb.ca/cic/datasets/iotdataset-2023.html); [MDPI](https://www.mdpi.com/1424-8220/23/13/5941) |
| CICIoV2024 (Neto et al., Internet of Things 101209) | 2024 | In-vehicle CAN bus | 2019 Ford with real ECUs; features ID and DATA_0..7 | DoS and spoofing (GAS, RPM, SPEED, STEERING_WHEEL) | [UNB](https://www.unb.ca/cic/datasets/iov-dataset-2024.html) |
| IoTPOT (YNU) | 2015– | Honeypot (Telnet), malware binaries | 900k attacks from 150k devices (Apr–Jul 2015) | malware families | [USENIX WOOT](https://www.usenix.org/conference/woot15/workshop-program/presentation/pa) |
| **CIC-YNU-IoTMal** | 2026 | **Hybrid host and network, multi-arch** | about 10k malware plus LLM-generated benign; PCAP 40 feat., SAR/STRACE 392–461 feat. | 7–8 families | [UNB](https://unb.ca/cic/datasets/ynu-iot-2026.html) |

- Survey critiques: N-BaIoT is limited to binary classification and few infected devices, and IoT-23 is criticized as simplistic. See the dataset survey "Network Intrusion Datasets: A Survey, Limitations, and Recommendations" — [arXiv 2502.06688](https://arxiv.org/abs/2502.06688). An older survey of IDS datasets — [arXiv 2110.00773](https://arxiv.org/abs/2110.00773).

### Inferences
- Gap to state in the thesis: earlier datasets lack per-architecture host behavior (syscalls and resources). CIC-YNU-IoTMal fills this gap, which justifies the choice of dataset.

### Gaps
- The exact MedBIoT record count and the TON_IoT record sizes were not on the fetched pages. TON_IoT points to a "Description_stats_datasets" folder for them.

---

## Q4. Feature types: static vs. dynamic vs. hybrid

### Takeaway
Static features (ELF headers, sections, strings, opcodes, CFG/function-call graphs, imported syscalls) are cheap but suffer from multi-architecture differences and from packing and obfuscation. Dynamic features (syscall traces, network traffic, CPU/memory/I/O resources) capture behavior regardless of ISA but need a sandbox and can miss dormant samples. Hybrid features combine both.

### Cited Findings
- "Feature-Oriented IoT Malware Analysis: Extraction, Classification, and Future Directions" groups IoT malware techniques by analysis approach (static, dynamic, hybrid, and others) and by feature types and processing — [arXiv 2509.03442](https://arxiv.org/abs/2509.03442).
- A deep-learning survey of XIoT malware analysis covers ELF-feature, opcode and function-call-graph works — [arXiv 2410.13894](https://arxiv.org/abs/2410.13894).
- An ICT Express 2020 survey (open access, DOAJ) argues that static methods are effective for the multi-architecture issue — [DOAJ](https://doaj.org/article/02336859a85441ffad7970739e4d0ff1).
- A JKSU-CIS 2022 review (open access) covers static and dynamic Linux malware tools and ML on discrete features — [DOAJ](https://doaj.org/article/ec496e7691ec40aea5fad2284fc47122).
- Static syscall extraction for Linux IoT ELF binaries reached F1 = 96.86% (preprint) — [Preprints.org 202407.0268](https://preprints.org/manuscript/202407.0268/v1).
- Hybrid opcode feature selection for ELF IoT malware (MDPI *IoT* 7(1):24, 2026) — [MDPI PDF](https://mdpi-res.com/d_attachment/IoT/IoT-07-00024/article_deploy/IoT-07-00024.pdf).
- Dynamic layers in CIC-YNU-IoTMal: PCAP (network flow statistics), STRACE (syscalls with timestamps and durations), SAR (CPU, memory, I/O per second) — [UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html).
- Dynamic evasion limit: dormant Mirai samples with small network footprints are largely missed (87.1% undetected under a per-binary split, preprint) — [Research Square](https://www.researchsquare.com/article/rs-10427932) (see the caveat in Q1).

### Inferences
- Syscall sliding-window counts are a "bag-of-syscalls over time windows" representation. They are architecture-agnostic at the semantic level, although syscall numbering and ABI differ per ISA, which may explain the per-architecture feature counts (392–461).

### Gaps
- No open source was found that explains why the SAR/STRACE feature counts differ per architecture.

---

## Q5. Feature selection and extraction methods

### Takeaway
There are three classic families: filter (variance, MI, χ², ANOVA-F), wrapper (RFE, sequential selection) and embedded (tree impurity or gain importance, L1/Lasso). SHAP-based ranking is increasingly used as a model-agnostic, consistent alternative to impurity importance. Extraction (as opposed to selection) includes PCA.

### Cited Findings
- Foundational taxonomy of filter, wrapper and embedded methods: Guyon & Elisseeff, "An Introduction to Variable and Feature Selection," *JMLR* 3:1157–1182, 2003 (open access) — [JMLR](https://www.jmlr.org/papers/v3/guyon03a.html) (canonical).
- RFE origin (SVM-RFE): Guyon et al. 2002, *Machine Learning* 46 — DOI [10.1023/A:1012487302797](https://doi.org/10.1023/A:1012487302797) (paywalled, canonical). Scikit-learn implementations: `VarianceThreshold`, `SelectKBest(mutual_info_classif / chi2 / f_classif)`, `RFE/RFECV`, `SelectFromModel` — [scikit-learn docs](https://scikit-learn.org/stable/modules/feature_selection.html) (canonical).
- Impurity-based importance is biased toward high-cardinality features, so prefer permutation importance — [scikit-learn docs](https://scikit-learn.org/stable/modules/permutation_importance.html) (canonical).
- IoT applications:
  - Aggregated mutual information plus PCA and ANOVA-F for IoT botnet detection on N-BaIoT (Sensors 2022, CC BY) — [PMC8749651](https://www.ncbi.nlm.nih.gov/pmc/articles/PMC8749651/).
  - Feature subset selection for malware detection in smart IoT platforms (Sensors 2021) — [PMC7919840](https://www.ncbi.nlm.nih.gov/pmc/articles/PMC7919840/).
  - RFE with XGBoost for IoT malware (ICOIACT 2024; access unconfirmed) — [ITS Scholar](https://scholar.its.ac.id/en/publications/optimal-feature-set-analysis-for-enhanced-iot-malware-detection-w/).
  - MI-gain feature selection for benchmarking IoT malware ML under data scarcity and drift — [arXiv 2601.18736](https://arxiv.org/abs/2601.18736).
  - Hybrid opcode selection for ELF IoT malware — [MDPI IoT 2026](https://mdpi-res.com/d_attachment/IoT/IoT-07-00024/article_deploy/IoT-07-00024.pdf).
- SHAP global importance (mean |SHAP|) for selection: TreeSHAP gives exact, consistent attributions for tree ensembles — [arXiv 1905.04610](https://arxiv.org/abs/1905.04610) (Lundberg et al., *Nature Machine Intelligence* 2:56–67, 2020, DOI 10.1038/s42256-019-0138-9; arXiv is the legal OA copy).

### Inferences
- With 392–461 SAR/STRACE features, a practical pipeline is: VarianceThreshold to drop constant syscalls, then a correlation filter, then MI or tree/SHAP ranking. Fit selection **inside the training folds only**, otherwise it is "test snooping" (Arp et al., Q7).

### Gaps
- I found no open paper applying SHAP-based selection specifically to syscall-window IoT malware features.

---

## Q6. ML/DL models for IoT malware detection

### Takeaway
On tabular features (which the SAR, STRACE and PCAP files are), gradient-boosted trees (XGBoost, LightGBM) and Random Forest usually match or beat deep nets at far lower cost. LSTM/CNN/Transformers help when the input is a raw sequence (syscall or packet sequences). Benchmarks support using trees as strong baselines and LSTM as a sequence comparison.

### Cited Findings (canonical, open access unless noted)
- Random Forest: Breiman, *Machine Learning* 45:5–32, 2001 — DOI [10.1023/A:1010933404324](https://doi.org/10.1023/A:1010933404324) (paywalled; free author PDF at [Berkeley Stat](https://www.stat.berkeley.edu/~breiman/randomforest2001.pdf)).
- XGBoost: Chen & Guestrin, KDD 2016 — [arXiv 1603.02754](https://arxiv.org/abs/1603.02754).
- LightGBM: Ke et al., NeurIPS 2017 (GOSS and EFB) — [NeurIPS proceedings](https://papers.nips.cc/paper/2017/hash/6449f44a102fde848669bdd9eb6b76fa-Abstract.html).
- LSTM: Hochreiter & Schmidhuber, *Neural Computation* 9(8), 1997 — DOI [10.1162/neco.1997.9.8.1735](https://doi.org/10.1162/neco.1997.9.8.1735) (paywalled; cite DOI).
- Trees vs. DL on tabular data: Grinsztajn, Oyallon, Varoquaux, "Why do tree-based models still outperform deep learning on tabular data?", NeurIPS 2022 Datasets & Benchmarks — [arXiv 2207.08815](https://arxiv.org/abs/2207.08815). Shwartz-Ziv & Armon, "Tabular Data: Deep Learning is Not All You Need" (XGBoost outperformed the proposed deep models) — [arXiv 2106.03253](https://arxiv.org/abs/2106.03253).
- IoT-specific: N-BaIoT used deep autoencoders per device for anomaly detection — [arXiv 1805.03409](https://arxiv.org/abs/1805.03409). DL surveys for XIoT malware (CNN, RNN/LSTM, GNN, Transformers) — [arXiv 2410.13894](https://arxiv.org/abs/2410.13894). Feature-oriented IoT malware survey — [arXiv 2509.03442](https://arxiv.org/abs/2509.03442).
- CNN-BiLSTM with SHAP for IoT malware reached up to 98.2% accuracy on N-BaIoT and IoT-23 (IEEE conference 2025; OA status unconfirmed) — [Clark University repository](https://commons.clarku.edu/student_publications/67).
- Boosted-tree and RF ensemble with SHAP on N-BaIoT — [Frontiers in Big Data 2026](https://www.frontiersin.org/journals/big-data/articles/10.3389/fdata.2026.1811967/full) (open access).

### Inferences
- Expect XGBoost or LightGBM to be the best on the SAR/STRACE/PCAP tabular data. An LSTM over consecutive windows of the same binary is the fair way to use temporal order. A row-wise LSTM on shuffled windows gives no sequence benefit.

### Gaps
- No open benchmark specifically on CIC-YNU-IoTMal was available (Table 8 is inaccessible).

---

## Q7. Explainable AI (SHAP, LIME) and XAI for IoT IDS/malware

### Takeaway
SHAP (Shapley-value additive attributions, which are unique under local accuracy, missingness and consistency) and LIME (local surrogate linear models) are the two dominant post-hoc XAI methods. TreeSHAP makes exact SHAP polynomial-time for RF, XGBoost and LightGBM. Many IoT IDS papers use SHAP and LIME to show which traffic or host features drive detection.

### Cited Findings
- SHAP: Lundberg & Lee, "A Unified Approach to Interpreting Model Predictions," NeurIPS 2017. It unifies LIME, DeepLIFT and others under additive feature attribution and proves Shapley values are the unique solution satisfying local accuracy, missingness and consistency. KernelSHAP is model-agnostic — [NeurIPS proceedings](https://papers.nips.cc/paper/2017/hash/8a20a8621978632d76c43dfd28b67767-Abstract.html); [arXiv 1705.07874](https://arxiv.org/abs/1705.07874) (canonical).
- TreeSHAP: Lundberg et al., "From local explanations to global understanding with explainable AI for trees," *Nature Machine Intelligence* 2020. It gives exact SHAP for trees in polynomial time, plus SHAP interaction values and global summary plots — [arXiv 1905.04610](https://arxiv.org/abs/1905.04610) (OA preprint of DOI 10.1038/s42256-019-0138-9).
- LIME: Ribeiro, Singh, Guestrin, "'Why Should I Trust You?': Explaining the Predictions of Any Classifier," KDD 2016. It fits a local interpretable surrogate around a perturbed instance — [arXiv 1602.04938](https://arxiv.org/abs/1602.04938) (canonical).
- XAI in IoT IDS:
  - Survey of XAI-based IDS for Industry 5.0 — [arXiv 2408.03335](https://arxiv.org/abs/2408.03335).
  - SHAP and LIME on DT and LR for IoT intrusion detection (BCU open-access repository) — [BCU PDF](https://www.open-access.bcu.ac.uk/16619/1/1-s2.0-S2542660525002288-main.pdf).
  - SHAP and LIME IIoT IDS on WUSTL-IIoT-2021 (ICHORA 2025) — [ATU open access](https://openaccess.atu.edu.tr/items/f0a49722-bc89-4ba4-a1e2-91e2bdb5ba44/full).
  - CNN-BiLSTM with SHAP for IoT malware, where SHAP highlights traffic statistics and temporal variability — [Clark](https://commons.clarku.edu/student_publications/67).
- Pitfall: Arp et al. list "spurious correlations" and "data snooping" among 10 ML-in-security pitfalls (30 top-tier papers reviewed). Explanations help reveal spurious artifacts — [arXiv 2010.09470](https://arxiv.org/abs/2010.09470); [USENIX Security 2022](https://usenix.org/conference/usenixsecurity22/presentation/arp).

### Inferences
- Use TreeSHAP (`shap.TreeExplainer`) for RF, XGBoost and LightGBM. Use DeepSHAP/GradientSHAP or KernelSHAP on a sample for the LSTM. Report global (beeswarm/bar) and local (waterfall) plots, and compare top features across architectures.

### Gaps
- I found no open paper applying SHAP to strace-window or sar features for IoT malware. This may be a novelty point for the thesis (not confirmed exhaustively).

---

## Q8. Evaluation metrics under class imbalance

### Takeaway
Accuracy is misleading when classes are imbalanced, as in malware vs. benign or family-level labels. Report Precision, Recall and F1 per class with **macro** averaging, and **MCC**, which uses all four cells of the confusion matrix and is only high when the classifier does well on both classes. Use grouped, leakage-free splits.

### Cited Findings
- Chicco & Jurman, "The advantages of the Matthews correlation coefficient (MCC) over F1 score and accuracy in binary classification evaluation," *BMC Genomics* 21:6, 2020 (open access). MCC is high only if the prediction is good on all four confusion-matrix categories, whereas accuracy and F1 can be over-optimistic on imbalanced data — [BMC Genomics](https://bmcgenomics.biomedcentral.com/articles/10.1186/s12864-019-6413-7); DOI 10.1186/s12864-019-6413-7 (canonical).
- Formulas: Precision = TP/(TP+FP), Recall = TP/(TP+FN), F1 = 2PR/(P+R), MCC = (TP·TN − FP·FN)/√((TP+FP)(TP+FN)(TN+FP)(TN+FN)), range [−1, 1]. Multiclass MCC (Gorodkin's R_K) is implemented in scikit-learn's `matthews_corrcoef` — [scikit-learn docs](https://scikit-learn.org/stable/modules/model_evaluation.html#matthews-correlation-coefficient) (canonical).
- PR curves are more informative than ROC on imbalanced data: Saito & Rehmsmeier, *PLoS ONE* 2015 — [PLoS ONE](https://journals.plos.org/plosone/article?id=10.1371/journal.pone.0118432) (canonical).
- Arp et al.'s pitfalls include inappropriate performance measures and base-rate fallacy (P7, P8) and data snooping. Data snooping covers test snooping (tuning on the test set), temporal snooping and selective snooping (cleaning with whole-dataset statistics) — [arXiv 2010.09470](https://arxiv.org/abs/2010.09470).
- Row-level random splits on CIC-YNU-IoTMal leak binaries between train and test. A per-binary protocol reveals a 15.8% miss rate (preprint) — [Research Square](https://www.researchsquare.com/article/rs-10427932).

### Inferences
- For a "dataset-bias" discussion, report macro-F1 and MCC per architecture. Also consider cross-architecture transfer (train on ARM, test on MIPS) as a robustness test.

### Gaps
- The CIC paper's chosen metrics and averaging (Table 8) are unknown.
