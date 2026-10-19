# Real-time / early detection of IoT/Linux malware from syscall sequences and host behaviour (sliding windows)

Scope note: about 15 searches and fetches, open-access sources only (arXiv, PMC/MDPI, UNB, man pages). Where only an abstract was reachable, that is stated. No piracy sites were used.

## 1. Early-stage malware prediction from syscalls, API calls and behaviour: window sizes, time budgets, accuracy at N seconds

### Takeaway
The main reference is Rhode et al. (2018). A bidirectional GRU over 1-second snapshots of 10 machine-activity metrics (not API calls) gets about 80% accuracy at 1 s, 93-94% at 5 s and about 96% at 9-19 s on a date-split Windows test set. Accuracy rises steeply over the first 4-6 s and then plateaus. Their follow-up paper moves from per-sample sandbox prediction to per-process live detection and shows the hard part: once every prediction can kill a process, F1 drops sharply, and smoothing over 2 consecutive windows (or requiring at least 2 alerts) is the cheapest fix. I found no paper that reports accuracy versus elapsed seconds specifically for Mirai/Gafgyt syscall traces.

### Cited Findings
- **Rhode, M., Burnap, P., Jones, K. (2018). "Early-stage malware prediction using recurrent neural networks." *Computers & Security* 77, 578-594, doi:10.1016/j.cose.2018.05.010.** Open preprint: [arXiv:1708.03513](https://arxiv.org/abs/1708.03513), [ar5iv HTML](https://ar5iv.labs.arxiv.org/html/1708.03513), [Cardiff ORCA](https://orca.cardiff.ac.uk/111627).
  - Goal: "predict whether or not a file is malicious using the first few seconds of file execution". They contrast this with typical dynamic analysis, which takes about 5 minutes. — [ar5iv](https://ar5iv.labs.arxiv.org/html/1708.03513)
  - Features: 10 continuous machine-activity metrics (system and user CPU, packets and bytes sent/received, memory, swap, number of processes, max PID), sampled once per second for 20 s. They avoided API calls because API calls are categorical, easy to manipulate and produce large input vectors. — [ar5iv](https://ar5iv.labs.arxiv.org/html/1708.03513)
  - Model: bidirectional GRU, 3 layers, 74 hidden units, dropout 0.3, about 4M parameters. The final ensemble of 3 configurations takes the max of their outputs and thresholds at 0.5. — [ar5iv](https://ar5iv.labs.arxiv.org/html/1708.03513)
  - Data: 2,345 benign and 2,286 malicious Windows 7 PEs. The 500-sample test set is split by **first-seen date**, so the test set is newer than training. — [ar5iv](https://ar5iv.labs.arxiv.org/html/1708.03513)
  - Accuracy versus time, single RNN (Table 7): 1 s 80%, 2 s 85%, 3 s 87%, 4 s 91%, 5 s 93%, 6 s 94%, 8 s 95%, 10 s 94%, 19 s 96%, 20 s 93%. Ensemble (Table 14): 1 s 79.5%, 2 s 83.7%, 3 s 88.5%, 4 s 91.9%, 5 s 93.95%, 6 s 95.3%, 9 s about 96%. — [ar5iv](https://ar5iv.labs.arxiv.org/html/1708.03513)
  - Baselines on the test set: GBT peaks at 92.6% and RF at 92.05%, against 96.0% for the RNN. Under 10-fold CV on the training set, GBT (95.8%) and RF (95.3%) beat the RNN (87.75%). — [ar5iv](https://ar5iv.labs.arxiv.org/html/1708.03513)
  - Family held out: Trojans score about 11% at 1 s and about 50% at 2 s, while bots score about 90%. — [ar5iv](https://ar5iv.labs.arxiv.org/html/1708.03513)
- **Rhode, M., Burnap, P., Wedgbury, A. "Real-time malware process detection and automated process killing." [arXiv:1902.02598](https://arxiv.org/abs/1902.02598)** (2019, v3 2022). Read via the arXiv PDF.
  - Abstract: the system stops fast-acting ransomware from corrupting 92% of files, at a 14% FPR that the authors say is "too high to adopt as-is". — [arXiv](https://arxiv.org/abs/1902.02598)
  - It names four challenges for real-time detection: separating signals from concurrent processes, using partial traces, keeping computation light, and the impact of automated killing. Supervised training "averages the error rate", but when a single prediction triggers a kill, those errors can no longer be averaged out. — [arXiv PDF](https://arxiv.org/pdf/1902.02598)
  - The 2018 sandbox model criticised: "malware which is inactive for the first 5 seconds is unlikely to be detected." — [arXiv PDF](https://arxiv.org/pdf/1902.02598)
  - Per-process test results: F1 falls from about 97/95 (whole application) to about 75-78 (per process). With killing, TNR drops from 79.7 to 59.6 and TPR rises from 82.9 to 90.2, because one malicious prediction is enough to kill. — [arXiv PDF](https://arxiv.org/pdf/1902.02598)
  - Smoothing that worked: a **rolling mean over 2 measurements** raised test TNR by 10-20 points (maximum 80.77) for a loss of about 3 points of TPR. Requiring **at least 2 cumulative alerts** gave similar results. Averaging over the whole process was rejected because "the damage is done" by the end, and because injected benign activity can dilute it. — [arXiv PDF](https://arxiv.org/pdf/1902.02598)
  - Table 5 compares 14 models on resource cost and F1. A decision tree is cheapest. A DT with 26 features scored the best validation kill-F1 (92.97), and an RF with 37 features scored the best test kill-F1 (77.85). — [arXiv PDF](https://arxiv.org/pdf/1902.02598)
  - Related work cited in this paper: Das et al. (FPGA + MLP over Linux system API calls) detected **46% of malware within the first 30% of execution at 2% FPR**. Ozsoy et al. (hardware performance counters) reached 94% detection at 7% FPR using partial traces of 10,000 instructions. Sun et al. reported 87% at 5 min and 91% at 10 min with concurrent programs. — [arXiv PDF](https://arxiv.org/pdf/1902.02598)
- **Sun, R. et al. "Learning Fast and Slow: PROPEDEUTICA for Real-time Malware Detection." [arXiv:1712.01145](https://arxiv.org/abs/1712.01145)**, accepted to IEEE TNNLS. A fast ML model sends borderline cases (scores between 30% and 70%) to a deep model over syscall sliding windows. It reports 94.34% accuracy and 8.75% FPR, with 41.45% of samples sent to the deep model. Detection takes "less than 0.1 seconds" on CPU. Data: 9,115 malware and 1,338 benign Windows programs. (Only the abstract was read, so window size and stride were not extracted.) — [arXiv](https://arxiv.org/abs/1712.01145)
- **Early classification of time series (general framework).** The usual loss is classification cost plus α times decision time (Dachraoui et al.), as implemented in tslearn's `NonMyopicEarlyClassifier`. — [tslearn docs](https://tslearn.readthedocs.io/en/latest/user_guide/early.html). MultiETSC treats earliness and accuracy as a Pareto front instead of tuning a single α. — [Ottervanger et al., ada.liacs.nl PDF](https://ada.liacs.nl/papers/OttEtAl21.pdf). A malware-specific early classifier uses PSO-tuned early stopping rules (Sharma & Kumar Singh, *Trans. Emerging Telecom. Tech.*, 2020). Only the abstract was seen. — [IIT BHU repository](https://idr-sdlib.iitbhu.ac.in/items/2b172a4c-f579-447f-b8f5-415f30e25626)

### Inferences
- The project's window (20 syscalls → count vector) plays the same role as Rhode's 1-second snapshot. "Accuracy at N windows" (N = 1, 2, 5, 10, 20, 50 …) is the direct analogue of Rhode's Table 7 and should be the headline figure.
- Rhode's results suggest a simple per-window model (RF/GBT/LightGBM on one window's count vector, or on a cumulative or rolling aggregate of the first N windows) plus a "k-of-last-m alerts" rule will probably beat a heavy RNN once cost is included. The RNN only won on the date-split test set.
- Malware that stays quiet at start-up (dormant Mirai, see section 2) is the main way early detection fails, and that limit should be stated explicitly.

### Gaps
- I found no published accuracy-versus-seconds curve for Linux/IoT syscall data or for Mirai in particular.
- PROPEDEUTICA's window size and stride were not extracted (only the abstract was read).

## 2. Syscall-based IoT/Linux malware detection (n-grams, frequency vectors, windows, LSTM/CNN) and results on Mirai/Gafgyt

### Takeaway
IoT syscall work mostly uses whole-trace n-gram, TF-IDF or frequency features, or sequence models (RNN/CNN/LSTM) over strace output collected in QEMU sandboxes. Few papers give per-family early-detection numbers. The most relevant recent work is a baseline/pitfalls preprint on CIC-YNU-IoTMal2026, the project's own dataset. It warns that row-level (per-window) random splits leak information and that per-binary evaluation shows about 15.8% of attack binaries are missed, mostly dormant Mirai samples.

### Cited Findings
- **Dataset: Dadkhah, S., Okey, O. D., Maret, S. A., Lo, Y.-W., Firouzi, A., Kuki, R., Sasaki, T., Yoshioka, K., Ban, T., Ozawa, S., Ghorbani, A. A. (2026). "CIC-YNU-IoTMal: A comprehensive multilayer dataset for static and dynamic analysis of IoT malware behavior." *Information Systems*, 102722.**
  - Samples were run in QEMU/OpenWrt VMs, with tshark (PCAP), strace (STRACE) and sar (SAR) collecting data. SAR records "at one-second intervals". Architectures: ARM, MIPS, MIPSEL, x86. Families: Mirai, Bashlite/Gafgyt, DarkNexus, Rudedevil, Agent, Generic, Tsunami, all from the IoTPOT honeypot. Benign samples were generated with LLMs. Sandbox code: https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox. The page does not state how long each sample runs or the strace window size. — [UNB CIC dataset page](https://unb.ca/cic/datasets/ynu-iot-2026.html)
  - STRACE row counts: ARM 645,518; MIPS 430,540; MIPSEL 516,679; x86 529,212. — [UNB](https://unb.ca/cic/datasets/ynu-iot-2026.html)
- **Baseline/pitfalls preprint on this dataset (Research Square rs-10427932, "Evaluation Pitfalls and Multimodal Baselines for the CIC-YNU-IoTMal2026 IoT Malware Dataset", authors not visible; the page is rendered by JS, so I only saw the abstract and search snippets):** 20,273 binaries.
  - A row-level random split "leaks information: every test window shares its binary (hash) with training and 3.04% have an exact duplicate feature vector there."
  - Window-level metrics "are weighted by per-sample window counts and hide a failure mode: under a leakage-free per-binary protocol, **15.8% of attack binaries go undetected**". The miss rate reaches **87.1% for binaries with small network footprints, mostly dormant Mirai samples**. — [Research Square](https://www.researchsquare.com/article/rs-10427932)
- **Manoharan et al. (IAJIT 2022).** IoT malware detection from syscall and opcode sequences with RNN, CNN and multichannel CNN, using IoTPOT samples. Search snippet only, no numbers extracted. — [IAJIT PDF](https://www.ccis2k.org/iajit/images/Year2022/No.2/20318.pdf)
- **Kunz (UZH master's thesis, 2022).** Raspberry Pi syscall traces covering attack phases of 4 malware types. Reports F1 99.2% with TF-DF on variable-length sequences and 92.9% F1 with TF-IDF on equal-length sequences. Snippet only. — [UZH Merlin](https://www.merlin.uzh.ch/publication/show/22996)
- **IEICE study.** ARM/MIPS IoT malware, 619 of 729 ARM samples are Mirai. Opcode and API n-grams, with API sequences collected via strace in VMs. Accuracy not extracted. — [IEICE PDF](https://globals.ieice.org/en_transactions/information/10.1587/transinf.2018OFL0007/_pdf)
- **Static alternative.** Syscalls and libc wrappers extracted statically from ARM binaries give F1 96.86% on 1,117 malware and 1,214 benign samples. The authors frame it as "preemptive", meaning no execution is needed. — [Electronics 13(15):2906, 2024, doi:10.3390/electronics13152906](https://doi.org/10.3390/electronics13152906)
- **Adversarial evaluation of IoT malware ML.** 3,000 Gafgyt/Mirai/Tsunami samples and 2,295 benign samples. — [arXiv:2108.13373](https://arxiv.org/abs/2108.13373)
- **False positives on syscall traces.** One source reports average FPR of 25.9% (RF) and 31.6% (DT) for syscall-trace botnet detection, partly because benign software also calls netstat, ping and similar tools that botnets use. This comes from a USPTO patent via a search snippet and was not verified in full. — [USPTO 11829475](https://image-ppubs.uspto.gov/dirsearch-public/print/downloadPdf/11829475)
- **Network-side early Mirai indicator.** Mirai scanning sends TCP SYN with destination ports split about 90% to 23 and 10% to 2323. — [arXiv:1901.04805](https://arxiv.org/abs/1901.04805)

### Inferences
- Mirai's early behaviour (bind/kill watchdog, prctl rename, fork/daemonise, then many socket/connect calls for telnet scanning) should show up in the first few 20-syscall windows. The 87.1% miss rate on "dormant" Mirai (seen in the snippet) suggests many samples never reach the scanning phase in the sandbox, for example when C2 is unreachable. Report "detectable within N windows" only over samples that actually show activity, and report dormant samples separately.
- Count vectors over 20 calls are already a bag of 1-grams. Cheap extensions: add bigram counts within the window, or concatenate the previous k windows (a stacked feature vector), so a tree model gets some order information without needing an RNN.

### Gaps
- I found no paper with open full text that reports Mirai-vs-benign syscall accuracy as a function of time or windows.
- The 2026 baseline preprint's per-modality scores and author list could not be read (JS-rendered page). Check the PDF manually.

## 3. How "real-time" is operationalised: latency, time-to-detect, throughput, numbers on IoT hardware

### Takeaway
Papers use three separate measures, often mixed together: (a) **detection delay or earliness**, meaning seconds or observations of behaviour needed before a correct decision (Rhode: 1-5 s); (b) **per-prediction inference latency** (PROPEDEUTICA under 0.1 s, Shamim et al. 5-8 ms per segment on a Raspberry Pi 4); and (c) **throughput and overhead** (packets or events per second, CPU and RAM). A defensible definition for the project: inference time per window must be much smaller than the time it takes to produce a window, AND time-to-detect is measured in windows and seconds from process start.

### Cited Findings
- Rhode (2018) frames real-time as a time budget. They compare "less than 5 seconds per file" against about 5 minutes of standard dynamic analysis. — [ar5iv](https://ar5iv.labs.arxiv.org/html/1708.03513)
- Rhode (2019) defines it by outcome. A detector must "act within seconds of the malware execution beginning", and they measure impact as **damage prevented** (92% of files saved). They also report a resource-versus-F1 table for 14 models, timed over 100 iterations with a batch of 100. — [arXiv PDF](https://arxiv.org/pdf/1902.02598)
- PROPEDEUTICA: "less than 0.1 seconds" to detect, CPU only. — [arXiv:1712.01145](https://arxiv.org/abs/1712.01145)
- **Shamim, N., Asim, M., Baker, T., Awad, A. I. (2023). "Efficient Approach for Anomaly Detection in IoT Using System Calls." *Sensors* 23(2):652, doi:10.3390/s23020652.** — [PMC9861298](https://pmc.ncbi.nlm.nih.gov/articles/PMC9861298/)
  - Markov-chain model over syscall segments, with segmentation by ACF plus a start-of-execution LCS pattern. Average segment is about 32 syscalls, which is close in scale to a 20-call window.
  - Evaluated on UNM Sendmail/LPR and on PiData (Raspberry Pi 4B 4 GB, DHT11 sensor, MQTT/Mosquitto). Accuracy 99.87-100%, FPR 0-0.86%.
  - **On-device timing (Pi):** 2,006 test segments took 16.91 s, i.e. **0.008 s per segment, 28.4% CPU, 37.9 MB RAM** (standalone). 410 attack segments took 0.005 s per segment. On a laptop: 0.001-0.002 s per segment.
  - The paper does not report detection latency, only per-segment processing time. The authors also say collecting syscalls with external tools is "tedious" and propose non-blocking acquisition as future work.
- **Kitsune (Mirsky et al., NDSS 2018), [arXiv:1802.09089](https://arxiv.org/abs/1802.09089)**: online network IDS designed for "a simple router", with a Raspberry Pi 3B used in the testbed. The talk summary claims performance comparable to offline detectors "even on a Raspberry PI". — [arXiv](https://arxiv.org/abs/1802.09089). A third-party measurement (DeviceRadar, [arXiv:2404.12738](https://arxiv.org/abs/2404.12738)) found Kitsune needed **about 1 s for the attack to build up plus 0.54 s of inference** under a 20 kpps flood. This illustrates that time-to-detect = data accumulation time + inference time.
- IoT-AD (network-level) reports under 2.12 ms on average per event classification. — [arXiv:2306.06764](https://arxiv.org/abs/2306.06764)

### Inferences
- Suggested definition for the thesis. Report:
  1. **Time-to-detect (TTD)** = number of windows (and seconds, using strace timestamps) from the first syscall of the sample until the first alarm that the decision rule accepts.
  2. **Inference latency per window** (p50/p99 ms, batch = 1, single CPU core, ideally on a Raspberry Pi or a constrained VM).
  3. **Throughput**: windows per second the model can handle, compared with the observed syscall rate.
  4. **Resources**: model size in KB and RAM.

  The pipeline is "real-time" if throughput exceeds the arrival rate and TTD is short, for example under a few seconds, before Mirai starts scanning or connects to C2.
- A 20-syscall window at typical rates (thousands of syscalls per second) arrives in milliseconds. A tree model scoring an approximately 100-dimensional count vector takes microseconds. The real bottleneck is therefore tracing overhead (section 4), not the model.

### Gaps
- I found no peer-reviewed Pi benchmark of a syscall-window classifier with RF/LightGBM. Measure it yourself.
- The Kitsune paper's own Pi throughput figure was not extracted.

## 4. Lightweight on-device HIDS for IoT: eBPF vs ptrace/strace vs auditd overhead

### Takeaway
ptrace-based strace is the most expensive way to collect syscalls: 1.71x slowdown on RocksDB, and up to 102x on a syscall-saturated microbenchmark. eBPF tracers cost roughly 1.04-1.37x on the same RocksDB workload, and about 1% at normal production syscall rates. The dataset was collected with strace, but a deployable detector should take the same 20-call count vectors from an eBPF probe on `raw_syscalls:sys_enter`.

### Cited Findings
- RocksDB benchmark versus an untraced baseline: Sysdig 1.04x (lowest), DIO (eBPF) 1.37x, **strace 1.71x (highest)**. The authors attribute strace's cost to the trap and context switching of ptrace. — [arXiv:2304.08569, "Diagnosing applications' I/O behavior through system call observability"](https://arxiv.org/abs/2304.08569)
- bpftrace `syscount.bt` man page: a tight loop of 4M `geteuid()` calls slows by 2.4x under the eBPF tool and **102x under strace**. At typical rates of 10k-50k syscalls/s, overhead is expected "closer to 1%". This is project documentation and a worst-case microbenchmark. — [Debian manpage syscount.bt(8)](https://dyn.manpages.debian.org/testing/bpftrace/syscount.bt.8.en.html)
- **ebpH** (Findlay, Carleton): an eBPF re-implementation of Forrest-style per-executable syscall-sequence profiling (pH). Reports negligible overhead on general Linux, not on IoT hardware. — [undergrad thesis PDF](https://www.cisl.carleton.ca/~will/written/coursework/undergrad-ebpH-thesis.pdf), [CCSL 2020 talk](https://www.cisl.carleton.ca/~will/written/talks/ebph-ccsl-2020.pdf)
- eBPF on Raspberry Pi 4B (network monitoring, informal blog post): about a 2.5% drop in average throughput. Low rigour. — [ebpfchirp Substack](https://ebpfchirp.substack.com/p/75-billion-iot-devices-and-countingbut)
- eBPF/XDP DDoS mitigation for IoT edge (network layer, Docker simulation): victim CPU fell from about 45% to about 12%. — [arXiv:2508.00851](https://arxiv.org/abs/2508.00851)
- Shamim et al. (Pi 4B): the detector itself used 25-28% CPU and 17-38 MB RAM. — [PMC9861298](https://pmc.ncbi.nlm.nih.gov/articles/PMC9861298/)

### Inferences
- In the thesis, state that the strace-based collection is an offline proxy, and propose eBPF (`bpftrace` or BCC `raw_syscalls:sys_enter` filtered by PID tree, writing to a ring buffer → a user-space 20-call sliding counter → the model) for deployment. If needed, cite the 1.71x vs about 1.04-1.37x numbers as justification.
- auditd: I found no reliable overhead figure in this pass.

### Gaps
- I found no rigorous peer-reviewed measurement of eBPF syscall-tracing overhead on a Pi or on MIPS/ARM routers. Many OpenWrt kernels lack BTF/eBPF support, which is a deployment caveat to verify.
- auditd overhead numbers were not found.

## 5. Evaluation protocols: accuracy vs number of windows, per-window vs per-sample voting, avoiding leakage

### Takeaway
Split by binary hash (GroupKFold or GroupShuffleSplit on sha256), and preferably also by time or family, following Rhode's first-seen-date split. Report window-level metrics only as a secondary result. The primary results should be per-sample metrics at prefix length N (an accuracy/F1/TPR/FPR-vs-N curve) and time-to-detect under an online decision rule (k-of-m alerts, rolling mean or a cumulative score), with FPR computed per benign sample.

### Cited Findings
- Row-level splits on CIC-YNU-IoTMal2026 leak information: every test window's hash also appears in training, and 3.04% of windows are exact duplicates. Window-level metrics hide a 15.8% per-binary miss rate. — [Research Square rs-10427932](https://www.researchsquare.com/article/rs-10427932)
- Splitting by time (first-seen date) and holding out a family or variant both reveal concept drift. With Trojans held out, accuracy at 1 s was about 11%. — [Rhode 2018, ar5iv](https://ar5iv.labs.arxiv.org/html/1708.03513)
- Rhode (2019) evaluates at 4 levels (each measurement, whole process, process tree, and with killing). It shows that per-measurement and whole-process metrics differ a lot from the outcome when an action is taken. A rolling mean of 2 or a rule of at least 2 alerts is the best cheap filter. Whole-trace averaging is rejected for real-time use. — [arXiv PDF](https://arxiv.org/pdf/1902.02598)
- Earliness vs accuracy is a trade-off. Report it as a curve or Pareto front, or as a cost of misclassification + α·delay. — [tslearn docs](https://tslearn.readthedocs.io/en/latest/user_guide/early.html); [MultiETSC](https://ada.liacs.nl/papers/OttEtAl21.pdf)

### Inferences: concrete protocol for the per-window count vectors
1. **Split:** `GroupKFold(groups=sha256)`, stratified by family. Also add one leave-one-family-out run, or a held-out set of Mirai variants.
2. **Prefix datasets:** for each N ∈ {1, 2, 3, 5, 10, 20, 50, 100} windows, build features only from windows 1..N of each sample. Options: (a) cumulative sum or mean of counts, (b) mean, std and max over the first N windows, which is the current aggregation truncated to N, (c) the last k windows stacked. Train one model per N, or a single model with N as a feature. Plot per-sample accuracy/F1/TPR@FPR=1% against N, and against seconds by converting with strace timestamps.
3. **Streaming model:** a per-window classifier (LightGBM/RF, or a small 1D-CNN/GRU over the last k windows) gives p_t at each step. Alarm when the rolling mean of p over m windows exceeds τ, or when there are k alerts out of m. Tune (k, m, τ) on validation to cap per-sample benign FPR, for example at 1% or below. Report the median and p90 TTD for Mirai, the share of Mirai samples detected within N windows or T seconds, and the per-benign-sample false alarm rate over the full benign run.
4. **Mirai requirement:** run a binary Mirai-vs-benign task and a Mirai-vs-rest task. Report dormant Mirai samples (few syscalls or network events) separately so they do not distort the early-detection curve.
5. **Latency:** time `predict` on one window with batch = 1 (p50/p99), and report the model size. Optionally run it on a Raspberry Pi or a QEMU ARM VM.
6. **Multimodal early fusion:** SAR has 1-second granularity (per the UNB page), so its first T seconds can be fused with syscall windows that have timestamps ≤ T. PCAP features, such as SYN to ports 23/2323, give a strong early network cue for Mirai ([arXiv:1901.04805](https://arxiv.org/abs/1901.04805)).

### Gaps
- I found no source that gives the per-sample run duration or the window-to-time mapping for CIC-YNU-IoTMal2026. Derive both from strace timestamps if they are kept in the raw data.
