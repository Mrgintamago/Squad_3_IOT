# Edge / Gateway / Hybrid / Federated Architectures for IoT Malware (Mirai) Detection

Scope: published system architectures that divide work across the IoT device, the edge/gateway and the cloud, to compare against the project's on-device design (QEMU ARM/MIPS OpenWrt, LightGBM, inference rewritten in C/C++, SHAP explanations; CIC-YNU-IoTMal 2026 strace + sar + pcap).

Source-access note: the Kitsune, N-BaIoT and DÏoT figures come from the authors' full-text arXiv preprints (PDF text extracted and read). The ACM TMIS "Edge-Based IDS" paper is paywalled, so only its abstract (via Crossref) was used. The MDPI IoT Raspberry Pi/SHAP paper returned HTTP 403, so only its search snippet was available and it is flagged as such.

## Q0. Candidate architectures: components, what runs where, network data, latency, cost, privacy, fit

### Takeaway
Six published patterns are useful comparators:
- (A) A gateway/bridge NIDS with online unsupervised learning (Kitsune).
- (B) Per-device autoencoders fed by a switch port-mirror (N-BaIoT).
- (C) A gateway detector with federated cloud aggregation (DÏoT).
- (D) A device-edge split host IDS using syscalls and process data (Mudgerikar et al. E-Spion / Edge-Based IDS).
- (E) A router IDS whose model is transpiled to C (IoTSHIELD), which is the closest match to this project's "C/C++ inference" goal.
- (F) Gateway multimodal fusion of pcap and sar on CIC-YNU-IoTMal (AAU thesis), the only work found that uses the same dataset.

None of them runs the detector inside the infected device itself. They all put it on a trusted gateway or edge, or split the work across both.

### Cited Findings

**A. Kitsune: gateway/router NIDS with online unsupervised learning (NDSS 2018)**
- Citation: Y. Mirsky, T. Doitshman, Y. Elovici, A. Shabtai, "Kitsune: An Ensemble of Autoencoders for Online Network Intrusion Detection," NDSS 2018. arXiv:1802.09089 — [arXiv](https://arxiv.org/abs/1802.09089)
- Pipeline: packet capture, then a Feature Extractor using damped incremental statistics per channel, then a Feature Mapper that clusters features into small groups, then KitNET (an ensemble of small autoencoders whose RMSEs feed an output autoencoder), then an anomaly score and threshold. Only one instance is held in memory during training. — [arXiv PDF](https://arxiv.org/pdf/1802.09089)
- Features: 23 statistics per time window over 5 damped windows (100 ms, 500 ms, 1.5 s, 10 s, 1 min), for 115 features in total. The statistics are kept in a hash table with O(1) update cost. — [arXiv PDF](https://arxiv.org/pdf/1802.09089)
- Placement: designed for "simple network routers" with no GPU. In the evaluation, a Raspberry Pi 3B was placed inline as a physical network bridge (an active wiretap with a USB-Ethernet adapter). — [arXiv PDF](https://arxiv.org/pdf/1802.09089)
- Throughput: the benchmark was coded in C++ with n = 198 features on a single core. With one autoencoder the Pi handled about 1,000 packets/s and a PC VM about 7,500. With 35 autoencoders this rose to about 5,400 on the Pi and 37,300 on the VM. The ensemble also reduced jitter in processing time. — [arXiv PDF](https://arxiv.org/pdf/1802.09089)
- Memory: in the C++ implementation, about 1 MB of RAM holds stats for roughly 1,000 network links (5 damped windows per link). The authors warn that a random-IP flood can exhaust feature-extractor memory, so the number of stored statistics should be capped. — [arXiv PDF](https://arxiv.org/pdf/1802.09089)
- Mirai: evaluated on a Wi-Fi network of 9 IoT devices and 3 PCs, with one camera infected by a real Mirai sample. Kitsune achieved a better EER than the offline GMM on the Mirai dataset, among others. — [arXiv PDF](https://arxiv.org/pdf/1802.09089)
- Network data sent: none beyond the gateway. Detection is local, so only alerts leave the box.
- Privacy: high. No raw data leaves the router, and no payload inspection is needed because the features are statistical.

**B. N-BaIoT: per-device deep autoencoders, network-based (IEEE Pervasive Computing 2018)**
- Citation: Y. Meidan, M. Bohadana, Y. Mathov, Y. Mirsky, D. Breitenbacher, A. Shabtai, Y. Elovici, "N-BaIoT: Network-based Detection of IoT Botnet Attacks Using Deep Autoencoders," IEEE Pervasive Computing 17(3), 2018. DOI 10.1109/MPRV.2018.03367731. Preprint arXiv:1805.03409 — [arXiv](https://arxiv.org/abs/1805.03409)
- Pipeline: (1) pcap captured through port mirroring on the switch that carries organisational traffic, (2) the same 115 Kitsune-style statistics per packet (host IP, MAC-IP, channel, socket; several time windows), (3) one deep autoencoder per device trained only on benign traffic, (4) continuous monitoring. — [arXiv PDF](https://arxiv.org/pdf/1805.03409)
- Model: encoder layers at 75/50/33/25% of the input size and a mirrored decoder, built in Keras. The threshold is mean + std of MSE on a benign optimisation set. The decision is a majority vote over a window ws, chosen as the smallest window that gives 0% FPR on the optimisation set. Single-instance decisions produced 5-7% false alarms. — [arXiv PDF](https://arxiv.org/pdf/1805.03409)
- Results: 9 commercial devices infected with Mirai and BASHLITE. TPR was 100% and mean FPR 0.007±0.01, compared with SVM 0.026, Isolation Forest 0.027 and LOF 0.086. Detection time was 174±212 ms. — [arXiv PDF](https://arxiv.org/pdf/1805.03409)
- Where it runs: a central monitor on the mirrored switch port, i.e. an edge server in an enterprise LAN. It does not run on the device.
- Data over network: a full mirrored copy of traffic to the monitor. That is bandwidth-heavy but sits inside the LAN.

**C. DÏoT: gateway detection with federated learning in the cloud (ICDCS 2019)**
- Citation: T. D. Nguyen, S. Marchal, M. Miettinen, H. Fereidooni, N. Asokan, A.-R. Sadeghi, "DÏoT: A Federated Self-learning Anomaly Detection System for IoT," IEEE ICDCS 2019. arXiv:1804.07474 — [arXiv](https://arxiv.org/abs/1804.07474)
- Components:
  - **Security Gateway** (the local Wi-Fi/Ethernet access gateway). It identifies the device type using AuDI, monitors traffic and runs the anomaly detection.
  - **IoT Security Service** (a cloud provider). It keeps a repository of device-type-specific models and aggregates the gateways' updates. — [arXiv PDF](https://arxiv.org/pdf/1804.07474)
- Rationale for placement: "on-device monitoring is rarely feasible", so monitoring happens on the gateway. — [arXiv PDF](https://arxiv.org/pdf/1804.07474)
- Pipeline: packets are mapped to symbols, then a GRU (3×128 hidden, lookback k = 20) predicts the probability of the next symbol. A window of consecutive low-probability packets triggers an alarm. — [arXiv PDF](https://arxiv.org/pdf/1804.07474)
- FL loop: the gateway requests the model for its device type, trains locally (17 epochs), and sends the weights to the service. The service averages them FedAvg-style, weighted by sample counts (McMahan et al.), over 3 rounds, and pushes the global model back. Implemented with Flask/socket.io and Keras. — [arXiv PDF](https://arxiv.org/pdf/1804.07474)
- Results: more than 30 devices, Mirai attack dataset. TPR 95.6% and 0 false alarms over one week of real smart-home deployment (14 devices). Mean detection time 257±194 ms. — [arXiv PDF](https://arxiv.org/pdf/1804.07474)
- Cost: 0.592 ms per packet prediction on a laptop CPU (i7-4600) and 0.081 ms on a desktop GPU, with no optimisation. The prototype gateway was a Kali laptop running hostapd and tcpdump, not router hardware. — [arXiv PDF](https://arxiv.org/pdf/1804.07474)
- Network data sent: model weights only, and no raw traffic leaves the home.

**D. Device-edge split host IDS using syscalls and process parameters (E-Spion, AsiaCCS 2019; Edge-Based IDS, ACM TMIS 2020)**
- Citation: A. Mudgerikar, P. Sharma, E. Bertino, "E-Spion: A System-Level Intrusion Detection System for IoT Devices," AsiaCCS 2019, pp. 493-500 — [DBLP](https://dblp.dagstuhl.de/pid/189/9270.html). A. Mudgerikar, P. Sharma, E. Bertino, "Edge-Based Intrusion Detection for IoT devices," ACM TMIS 11(4), 2020, DOI 10.1145/3382159 — [Crossref](https://api.crossref.org/works/10.1145%2F3382159) (paywalled, abstract only)
- Design per the abstract: each device is profiled by its behaviour using running process parameters and system calls, and anomalies are flagged. The "modular design and device-edge split" keeps overhead on the IoT device minimal. Evaluated on 3,973 traditional IoT malware samples and 8 types of file-less attack. — [Crossref](https://api.crossref.org/works/10.1145%2F3382159)
- Quantitative overhead and latency numbers were NOT obtained (paywall). See Gaps.
- This is the published pattern closest to "lightweight host agent on the device (strace + sar) → features → model on the edge".

**E. IoTSHIELD: router IDS with Random Forest transpiled to C (SBSeg 2026, extended abstract)**
- Citation: M. R. Guimarães, D. M. Mascarenhas, "IoTSHIELD: Sistema de Detecção de Intrusão contra Botnets para Roteadores e Dispositivos de Borda," SBSeg 2026 (Anais Estendidos, WTICG) — [PDF](https://sol.sbc.org.br/index.php/sbseg_estendido/article/download/44507/44270/)
- Pipeline:
  - Offline in Python: pcap is turned into bidirectional flows with Scapy, then 17 behavioural flow features (duration, PIAT, SYN counts, in/out ratio, concurrent flows, is_discovery_protocol), then a Random Forest.
  - The model is transpiled to native C with **m2cgen**, so no external libraries are needed on the router.
  - On the router, libpcap captures traffic live, the C model scores each flow, and a threshold of 0.6 triggers a firewall block. — [PDF](https://sol.sbc.org.br/index.php/sbseg_estendido/article/download/44507/44270/)
- Testbed: 5 Docker containers (the router, a C&C server, 2 Mirai bots and a victim web server), with the router throttled to emulate a home router (1.15 GHz single core, 128 MB RAM). — [PDF](https://sol.sbc.org.br/index.php/sbseg_estendido/article/download/44507/44270/)
- Results: more than 578k packets/s on emulated single-core hardware, and 36.8 MB RAM (per the fetch summary). Inference latency fell from a Python-bound limit to "sub-microsecond" levels after transpiling to C. On 318k flows, accuracy and F1 were 99.94%, with FP 133 out of 159,105 benign flows (0.08%). The 60 s Mirai SYN flood was blocked shortly after it started. — [PDF](https://sol.sbc.org.br/index.php/sbseg_estendido/article/download/44507/44270/)
- Caveat: this is a 2-page-scale student workshop paper whose training data mixes CICIDS-2017 benign traffic with IoT-23 Mirai captures, so the near-perfect scores should be read with caution.

**F. Gateway multimodal fusion on CIC-YNU-IoTMal (AAU master's thesis 2026)**
- Citation: R. Thapa, K. Rai, "AI-Based Intrusion Detection for IoT Networks," M.Sc. thesis, Aalborg University, 2026 — [AAU projekter](https://projekter.aau.dk/ai-based-intrusion-detection-for-iot-networks-a88278a3.html)
- Uses PCAP and SAR from CIC-YNU-IoTMal with "row-level multi-modal fusion". Random Forest reaches F1-macro 0.9766, against 0.4636 for network-only features. Coarse-grained fusion "harms minority-class detection". Gafgyt and Mirai remain confused. An escalating response chain (log, alert, block, isolate) runs at the IoT gateway, with feedback-adjusted thresholds, 99.6% containment and 0 FP on benign traffic. — [AAU projekter](https://projekter.aau.dk/ai-based-intrusion-detection-for-iot-networks-a88278a3.html)
- Caveat: the abstract page is marked as AI-generated from the full text, so verify against the PDF. It is not peer-reviewed. Latency and XAI were not reported on the page.

**Other hybrid patterns seen, not deeply verified**
- SIMBIoTA (BME CrySyS): a backend computes a similarity-hash signature DB, and devices download it and detect locally. The authors are studying hybrid local detection with occasional outsourcing to the backend (SIMBIoTA-Cloud). — [BME thesis page](https://www.hit.bme.hu/edu/thesis/data?id=20580)
- MADEA: network monitoring flags suspicious devices and remote attestation confirms malware. The reported 100% TPR and 1.2% FPR come only from a third-party review site and are unverified. — [Moonlight review](https://themoonlight.io/review/madea-a-malware-detection-architecture-for-iot-blending-network-monitoring-and-device-attestation)

### Inferences
- Comparison matrix for the project (synthesised from the findings above):

| Arch | Runs on device | Runs on edge/gateway | Cloud | Data on wire | Reported latency | Fit for QEMU student project |
|---|---|---|---|---|---|---|
| A Kitsune | nothing | FE + KitNET (C++) | – | none (alerts) | packet-level; ~5.4k pkt/s on Pi 3 | High: run on the QEMU OpenWrt router or as a bridge VM; open source |
| B N-BaIoT | nothing | per-device AEs on mirror port | – | full mirrored pcap | 174±212 ms | Medium: easy offline, heavy online (Keras) |
| C DÏoT | nothing | type ID + GRU | FL aggregator | model weights | 257±194 ms | Low-medium: FL needs several gateways, overkill for 1 lab |
| D Device-edge split | syscall/process agent | model | – | feature vectors | n/a (paywalled) | High: matches strace + sar agent → edge LightGBM |
| E IoTSHIELD | nothing | RF→C (m2cgen) + libpcap + firewall | – | none | sub-µs inference | Very high: same "Python train → C inference" idea |
| F AAU fusion | (sar collection) | fused RF + response chain | – | sar + flow features | n/a | High: same dataset |

- Only an on-device design can see strace/sar host signals without an agent. Every network-only design (A, B, C, E) loses the host modalities, and design F shows network-only features alone score far worse on this dataset (F1 0.46 against 0.98 fused).
- A defensible plan is a two-tier hybrid. A tiny C agent on the QEMU device does windowed syscall counts and sar metrics, and either scores them locally with LightGBM compiled to C, or ships the feature vectors (a few hundred bytes per window) to the gateway/edge. A Kitsune/IoTSHIELD-style network detector runs on the OpenWrt router. This combines the D and E/A patterns.

### Gaps
- No overhead, latency or bandwidth numbers were obtained for the Mudgerikar device-edge split IDS (ACM paywall). The AsiaCCS full text was not found open-access.
- No published system was found that runs on QEMU-emulated MIPS/ARM OpenWrt specifically. IoTSHIELD used throttled Docker and Kitsune used a physical Pi 3.

## Q1. Gateway/router-level network detection: systems, latency and throughput on Pi/router hardware

### Takeaway
Gateway NIDS for Mirai are well proven. Kitsune runs at about 5,400 packets/s on one core of a Pi 3B in C++. IoTSHIELD reports more than 578k packets/s on an emulated 1.15 GHz single core after transpiling its RF model to C. N-BaIoT and DÏoT detect Mirai in about 0.17-0.26 s on average.

### Cited Findings
- Kitsune throughput: about 1,000 pkt/s (k = 1) to about 5,400 pkt/s (k = 35) on a Pi 3B single core, and 7,500 to 37,300 pkt/s on a PC VM, with n = 198 features in C++. — [Kitsune arXiv PDF](https://arxiv.org/pdf/1802.09089)
- Kitsune's design requirement is that the "packet processing rate must exceed the expected maximum packet arrival rate", meaning no queue may build up. — [Kitsune arXiv PDF](https://arxiv.org/pdf/1802.09089)
- N-BaIoT detection time was 174±212 ms with a majority-vote window. — [N-BaIoT arXiv PDF](https://arxiv.org/pdf/1805.03409)
- DÏoT detection time was 257±194 ms, with 0.592 ms per packet on a laptop CPU. — [DÏoT arXiv PDF](https://arxiv.org/pdf/1804.07474)
- IoTSHIELD: more than 578k pkt/s and 36.8 MB RAM on emulated 1.15 GHz / 128 MB router hardware. The RF was converted to C with m2cgen, and libpcap is used for capture. — [IoTSHIELD PDF](https://sol.sbc.org.br/index.php/sbseg_estendido/article/download/44507/44270/)
- A Princeton study argues that home gateway routers or middleboxes can detect local IoT DDoS sources with low-cost ML, using IoT-specific traffic regularities (few endpoints, regular inter-packet intervals). — [Doshi, Apthorpe, Feamster, arXiv:1804.04159](https://arxiv.org/pdf/1804.04159)
- A Missouri State thesis on deep-learning botnet detection at the IoT access network reports 334 ms to 2 s runtime latency on a Raspberry Pi (search snippet only). — [BearWorks thesis](https://bearworks.missouristate.edu/theses/3580)

### Inferences
- For LightGBM on an OpenWrt router, the IoTSHIELD route of exporting trees to C is the direct analogue. Tree ensembles reduce to if/else code with no runtime dependency, which fits MIPS routers with 64-128 MB RAM.
- The reported numbers are not directly comparable. Kitsune is per-packet with an autoencoder, IoTSHIELD is per-flow with RF, and DÏoT/N-BaIoT report time-to-detect rather than per-sample cost. The project should report both per-inference µs and time-to-detect.

### Gaps
- No peer-reviewed benchmark was found of an ML IDS running on actual OpenWrt MIPS router hardware with measured CPU%.

## Q2. Hybrid: lightweight host agent on device plus model on edge server

### Takeaway
The main published example is Mudgerikar, Sharma and Bertino's device-edge split IDS (syscalls plus process parameters, 3,973 malware samples). Its quantitative overhead figures are behind a paywall. Reported latency and bandwidth figures for this pattern were not found in open sources.

### Cited Findings
- Device-edge split, system-level IDS using process parameters and system calls, with "minimal overhead on the IoT devices", evaluated on 3,973 IoT malware samples and 8 file-less attacks. — [Edge-Based IDS, ACM TMIS 2020 (abstract via Crossref)](https://api.crossref.org/works/10.1145%2F3382159)
- A slide deck on the authors' work notes that system-level anomaly detection suits IoT because IoT devices run few applications, unlike general-purpose computers. — [SlideShare summary](https://www.slideshare.net/slideshow/paper-sharingedge-based-intrusion-detection-for-iot-devices/250767946)
- A Drexel work collects kernel-level syscalls on a constrained IoT device, applies lightweight NLP, and classifies with LR or NN. The framework spans the IoT device, a gateway and a VarIoT server (search snippet; full text not read). — [NSF PAR](https://par.nsf.gov/servlets/purl/10465253)
- DÏoT explicitly rejects on-device monitoring as "rarely feasible" and monitors at the gateway instead. — [DÏoT arXiv PDF](https://arxiv.org/pdf/1804.07474)
- SIMBIoTA pushes a signature database from the backend to devices for local detection, the reverse direction of a hybrid. — [BME](https://www.hit.bme.hu/edu/thesis/data?id=20580)

### Inferences
- Bandwidth estimate for the project (an inference, not from a source): a sar window of about 20-40 numeric metrics plus a syscall-count histogram of about 100-300 bins, sent as float32 once per window, is roughly 0.5-1.5 KB per window. At a 1-5 s window that is under 1.5 KB/s per device. Compare this with N-BaIoT's mirroring of full traffic.
- Trade-off: the hybrid keeps the device CPU low because it collects only, but it adds a network round trip and fails open if the link or edge goes down. Malware that controls the device can also kill or spoof the agent, which is the reason DÏoT assumes a trusted gateway.

### Gaps
- No open-access numbers were found for agent CPU overhead, feature upload size, or end-to-end latency in device-edge split IoT IDS.

## Q3. Federated learning IDS for IoT: when it is worth it

### Takeaway
FL is worth using when there are many independent sites (homes or gateways) holding private, non-shareable data of the same device types. In a single-lab project with one emulated device set, FL adds complexity, accuracy loss and poisoning risk with no privacy benefit.

### Cited Findings
- DÏoT: FL lets gateways share only model weights. Each client needs little data: under 25 h of traffic gives FPR = 0, or about 2.5 h each with 10 clients. TPR drops slightly as the number of clients grows (5/9/15 clients compared with centralised training). — [DÏoT arXiv PDF](https://arxiv.org/pdf/1804.07474)
- DÏoT: device-type-specific models beat a single global model. The single model's FPR rose from 0% to 0.67%, which would mean about 8 false alarms per day per home. — [DÏoT arXiv PDF](https://arxiv.org/pdf/1804.07474)
- DÏoT: the cloud correlates alerts across gateways to tell firmware updates (many gateways alerting at once) from outbreaks, with a human confirming. — [DÏoT arXiv PDF](https://arxiv.org/pdf/1804.07474)
- Rey et al.: FL MLP and autoencoders on N-BaIoT reach results similar to centralised training while preserving privacy, and beat purely local training. FedAvg is highly vulnerable to poisoning, even by a single adversary. Robust aggregation helps but is not sufficient. — [Rey, Sánchez Sánchez, Huertas Celdrán, Bovet, Jaggi, arXiv:2104.09994 (Computer Networks 2022)](https://arxiv.org/abs/2104.09994)

### Inferences
- For this project, FL is a "related work / future work" item, not the main architecture. If it is demoed, simulate 3-5 QEMU gateways with Flower or a hand-rolled FedAvg. LightGBM is not natively FL-friendly, because tree models need specialised federated protocols, so an MLP or autoencoder would be the FL candidate.

### Gaps
- No FL paper was found that uses host syscall or sar data from IoT devices; the existing ones are network-only.

## Q4. How SHAP/XAI explanations are delivered and what online SHAP costs

### Takeaway
Deployed designs keep SHAP off the per-packet hot path. They explain only flagged alerts, use TreeSHAP on tree models, or use SHAP offline for feature selection and then deploy a smaller model. TreeSHAP cost varies hugely by model: 700.8 s for Random Forest against 1.47 s for XGBoost on 5,000 samples.

### Cited Findings
- Explanation is usually treated as a "computationally free post-processing step", which this study disputes. On CICIoT2023, TreeSHAP for 5,000 samples took 700.759 s for RF and 1.471 s for XGBoost. Selective explanation policies saved 28-32% of compute at about 90% FN-coverage, and 15-23% at about 95% (balanced test), with smaller savings at attack-heavy natural prevalence. — [Tolay, arXiv:2608.10349 (Aug 2026)](https://arxiv.org/abs/2608.10349)
- A Raspberry Pi IIoT system uses SHAP for per-alert explanations, with 96.4% accuracy, 2.1% FP and 35 ms average detection on edge devices (search snippet only; the MDPI page returned 403, so it is unclear whether SHAP falls within the 35 ms). — [MDPI IoT 6(3):53](https://www.mdpi.com/2624-831X/6/3/53)
- A decision tree with SHAP is proposed for real-time edge use. The low latency comes from the simple model. — [arXiv:2601.14305](https://arxiv.org/abs/2601.14305v1)
- SHAP-guided feature pruning followed by knowledge distillation gives a student model about 1000× smaller with macro-F1 > 0.986 and millisecond inference. SHAP is used only offline. — [arXiv:2512.19488](https://arxiv.org/pdf/2512.19488)

### Inferences
- Recommended delivery for the project:
  1. The device or edge computes the label and score in C.
  2. Only when the score exceeds the threshold, compute SHAP. The cheap option is LightGBM's built-in TreeSHAP via `predict(..., pred_contrib=True)` on the edge/PC side ([LightGBM Booster.predict docs](https://lightgbm.readthedocs.io/en/latest/pythonapi/lightgbm.Booster.html); not re-fetched this session).
  3. Send an alert JSON with the top-k features and their SHAP values to a dashboard (Grafana, Streamlit or Flask).
  4. Use global SHAP (summary plots) offline in the report.
- LightGBM-type GBDT models fall on the cheap end of the TreeSHAP cost spectrum (as XGBoost does, from the same family), so per-alert SHAP on the edge is feasible. Running SHAP on the MIPS guest is unnecessary.

### Gaps
- No source was found with SHAP-per-alert latency measured on ARM/MIPS router-class hardware. The hardware used in arXiv:2608.10349 was not stated on the abstract page.

## Q5. Multimodal fusion (host + network): early vs late, and where to fuse

### Takeaway
Host and network fusion consistently improves detection; on CIC-YNU-IoTMal, adding sar to network features took RF from F1 0.46 to 0.98. Published fusion is mostly early (feature-level or row-level) and happens at a central or gateway point. Late fusion (one classifier per modality, then voting or stacking) is the alternative suggested when modalities arrive at different places or rates.

### Cited Findings
- On CIC-YNU-IoTMal, row-level fusion of PCAP and SAR gives RF F1-macro 0.9766, against 0.4636 for network-only. Coarse-grained fusion hurts minority classes. — [AAU thesis 2026](https://projekter.aau.dk/ai-based-intrusion-detection-for-iot-networks-a88278a3.html)
- Fusing network (inter-host) and audit (intra-host) data improved every model, for example 1D-CNN accuracy rose from 81.72% to 99.32%. Fused features could be cut by more than half, and PCA was 54× faster than UMAP at similar accuracy. — [Singh et al., ICISSP 2026](https://research-information.bris.ac.uk/en/publications/multi-modal-model-for-embedding-network-and-audit-data-for-iot-an/)
- CMD co-analyses the hardware and network domains for IoT malware, arguing that a single perspective cannot follow the multi-stage malware lifecycle (abstract only). — [SMU InK](https://ink.library.smu.edu.sg/sis_research/8740)
- SLIFER contrasts late fusion (separate classifiers per feature family, then combined) with early fusion in malware pipelines. — [arXiv:2405.14478](https://arxiv.org/pdf/2405.14478)
- XMD uses late fusion through majority voting or stacked logistic regression (mobile hardware telemetry). — [arXiv:2206.12447](https://arxiv.org/pdf/2206.12447)
- A NetFlow survey distinguishes early, mid-level and late fusion, with trade-offs in robustness, interpretability and deployment cost (search snippet). — [arXiv:2602.05594](https://arxiv.org/pdf/2602.05594)

### Inferences
- Where to fuse in this project:
  - **Early fusion on the device**: strace and sar are both local and can be aligned per time window. pcap flow features from the router must be time-aligned and sent back to the device, which is awkward.
  - **Late fusion at the gateway**: the device sends a host-model score with its SHAP top-k, the router computes a network-model score, and the gateway combines them by max, weighted average or a stacked LR. This needs no raw-data exchange, degrades gracefully if one modality is missing, and gives a SHAP explanation per modality.
  - Late fusion fits the hybrid "on-device host model + router network model" comparison best. Early fusion gives the best single-model accuracy for offline evaluation.

### Gaps
- No published IoT system was found that fuses strace syscall windows specifically with network flows. Existing fusion work uses audit logs, hardware telemetry or sar, and none reports fusion latency on embedded hardware.
