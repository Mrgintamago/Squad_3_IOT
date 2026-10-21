# Early, Explainable IoT Malware Detection at the Edge

Research review and proposed thesis evaluation • 2 October 2026

> **Ghi chú lưu trữ (2026-10-20):** Bản review dưới đây được giữ nguyên văn. Lúc viết, người review **chưa xem repo** (mục 1). Phụ lục A ở cuối file đối chiếu từng giả định của review với code hiện tại trong `src/` — đọc phụ lục đó trước khi dùng review để sửa kế hoạch trong `reports/Báo cáo tổng hợp - Kiến trúc phát hiện mã độc IoT.md`.

## 1. Research conclusion and scope

A defensible project is an empirical study of the trade-offs among early detection, deployable telemetry, generalization, explanation quality, and edge resource cost. A promising central question is:

**How much detection quality survives when a multimodal sandbox classifier is restricted to causally available, gateway-observable features, short observation horizons, and a compact model?**

This review covers 27 selected research papers, dataset resources, and technical references. It prioritizes original papers, author manuscripts, official dataset pages, and project documentation. It is a targeted literature review, not an exhaustive systematic review or a claim of bibliographic completeness. Publication status and experimental context matter more than headline accuracy.

The repository was not supplied or inspected. The reported 1,147 features, 465 strace features, 0.99 accuracy, approximately 0.70 macro-F1, and leave-ARM-out results are user-provided context, not independently reproduced findings. CIC-YNU-IoTMal is a plausible dataset match; its identity and release must be confirmed against the project.

The official CIC-YNU-IoTMal resource describes ARM, MIPS, MIPSEL, and x86 sandbox executions with PCAP, STRACE, and SAR. Collection uses QEMU/OpenWrt; SAR is sampled each second. It also says benign programs were generated using LLMs. That provenance should motivate additional tests on ordinary device workloads. [1]

## 2. Closely related detection and deployment systems

| Work | Main approach and evidence | Relevance and boundary |
|---|---|---|
| Kitsune, NDSS 2018 [2] | Online network anomaly detection using an ensemble of autoencoders and incremental traffic statistics; includes Raspberry Pi 3B experiments. | Strong streaming baseline. Anomaly detection is a different task from malware-family attribution. Its benign training assumption also deserves scrutiny. |
| N-BaIoT, 2018 [3] | Device-oriented autoencoders using 115 network statistics across five temporal scales; evaluated with Mirai and BASHLITE. | Useful network-only and multiscale baseline. Its reported mean attack-detection delay is 174 ± 212 ms in its experiment; this is not a portable LightGBM inference benchmark. |
| EDIMA, 2019 [4] | Detects network activity during bot scanning and infection, with modular parsing, classification, and policy components. | Motivates detecting infection-related behavior before a later attack, rather than labeling only attack traffic. |
| Extended EDIMA, Computers & Security 2022 [5] | Aggregate traffic classification plus autocorrelation-based bot identification; Python implementation on Raspberry Pi 3B+. | The inspected author manuscript calls its detector offline. Five-minute capture sessions yield mean traffic-detection delay 415.6 s, subsequent bot-identification delay 342.4 s, and average RAM 96.2 MB. “Early” does not imply subsecond operation. |
| IoT-KEEPER, IEEE TNSM 2020 [6] | Fuzzy clustering/interpolation at a gateway, followed by network access restrictions. | Close precedent for detection plus containment. Its Pi controller process uses approximately 122 MB RSS, illustrating the need to count infrastructure overhead. |
| Realguard, Sensors 2022 [7] | Incremental network features and a compact DNN, with Raspberry Pi evaluation and an action manager. | Reports about 10,600 packets/s. It evaluates network attack classes, including a CICIDS2017-derived setup, so its scores cannot be ranked directly against sandbox malware-family F1. |
| Embedded tree-based thermostat IDS, Sensors 2024 [8] | CatBoost on an ESP32 using locally retrievable features; reported binary accuracy 98.71% and 276 μs inference. | A concrete counterexample to blanket claims that on-device detection is impossible. The task and feature collection differ substantially from SAR/strace/PCAP malware analysis. |
| ENIMANAL, Computers & Security 2023 [9] | Cross-architecture dynamic analysis with system-call graphs, semantic representations, and graph neural networks. | Related work for representation portability. The publisher abstract supports the approach; no numerical superiority claim is made here. |
| MDABP, Sensors 2023 [10] | VM-based dynamic analysis using host-observed system calls and KNN. | Useful contrast between sandbox analysis and actual endpoint deployment. The abstract-level description does not establish suitability for a passive gateway. |

These systems provide architectural precedents. Their different datasets, class labels, observation periods, hardware, and scoring units prevent a meaningful cross-paper accuracy leaderboard. A valid thesis comparison reimplements selected ideas under one evaluation protocol or explicitly presents them as qualitative related work.

## 3. Recent work affecting the research gap

An August 26, 2026 Research Square preprint by Zhang and colleagues audits CIC-YNU-IoTMal2026. It examines hash overlap, window-versus-binary scoring, label policy, and architecture holdouts. Under its row-random split, every test window shares a binary with training, but it does not find score inflation from that split in this particular experiment. Its task is binary detection, unlike the proposed family classifier. Treat it as closely related, unreplicated preprint evidence. [11]

Lyon, Saeedizade, and Sengupta compare Random Forest, LightGBM, logistic regression, and an MLP on IoT-23, including data scarcity and temporal robustness. The author manuscript states acceptance at IEEE CCNC 2026. It strengthens the case for evaluating deployment drift rather than only within-dataset accuracy. [12]

Korba, Diaf, and Ghamri-Doudane's 2024 arXiv work examines early botnet detection through C2 traffic with packet and flow representations. Its most relevant contribution here is the explicit focus on pre-attack communication. The reviewed record is an arXiv version; publication status beyond that was not established. [13]

**Novelty implication:** using LightGBM with SHAP, trying a small feature subset, or adding a dashboard is insufficient by itself to establish a research gap. A stronger contribution jointly evaluates causal prefixes, deployable features, architecture shift, and an operational false-alarm budget. Whether that exact combination is novel still requires a focused comparison against the closest papers and the final repository implementation.

## 4. Corrections to the supplied assessment

| Statement or implication | More precise interpretation |
|---|---|
| Full-run statistics mean the malware must finish. | They require the end of the recorded observation run. A sandbox may terminate an observation while malware would otherwise continue indefinitely. Prefix statistics are possible, but change the training distribution. |
| On-device detection will fail. | The present pipeline has not demonstrated suitability for the target device. Small, purpose-built detectors can run on microcontrollers. [8] |
| A gateway can execute the multimodal classifier. | It can execute the model, but cannot observe another device's strace or SAR without an endpoint agent or explicit telemetry interface. Inference placement does not solve feature availability. |
| strace is always too expensive. | ptrace introduces overhead; its magnitude depends on workload and filtering. strace's seccomp-bpf option can reduce unnecessary tracing stops. Measure the complete instrumentation cost on the actual target. [22] |
| N windows establish real-time latency. | N windows establish an observation budget. Seconds require timestamps, known alignment, and a precise window definition. Overlapping windows are not independent and N windows need not mean 20N unique calls. |
| A Raspberry Pi is ARM, so it matches the held-out ARM data. | Inference hardware architecture and the architecture of the machine generating telemetry are separate variables. Running inference on ARM does not validate classification of unseen ARM endpoint behavior. |
| QEMU substitutes for Raspberry Pi timing. | QEMU supports compatibility experiments. Its documentation explicitly says instruction counting is not cycle-accurate hardware emulation. Timings must be labeled as emulated-environment measurements. [21] |
| 1,923 Mirai false positives mean 1,923 healthy devices blocked. | In multiclass classification, these include other malware families predicted as Mirai. The full confusion matrix is required to count benign devices incorrectly flagged malicious. |
| SHAP identifies the reason a device was infected. | SHAP attributes the model output to input features. It does not establish the causal mechanism of infection or prove the predicted family. [26] |
| Fewer features guarantee a smaller, faster tree model. | Model structure and runtime overhead also matter. Feature reduction must be followed by measured retraining and deployment evaluation. The thermostat paper even reports cases where feature selection did not reduce inference time or program storage. [8] |
| Reboot cures Mirai. | The original Mirai study describes nonpersistent infections, but that observation should not become a universal recovery rule for every variant or compromised device. [23] |

Using the supplied confusion counts, Mirai precision is 2696 / (2696 + 1923) = 0.5837. This is consistent with 0.58. It says nothing by itself about benign false-positive rate, which needs the number of benign cases and their predictions.

Likewise, a fall in cross-architecture performance is evidence of transfer failure under that test. It does not isolate architecture as the cause: family composition, kernel, toolchain, runtime, missing columns, failed execution, and workload can be confounded with architecture.

## 5. Define the prediction task before comparing models

Separate three outputs:

1. **Maliciousness:** Is this observed behavior malicious or benign?
2. **Family:** If malicious, which known family is most consistent with it?
3. **Action eligibility:** Is there sufficient validated evidence for the configured response?

A family-only classifier trained without representative benign data cannot justify benign-versus-malicious operational claims. A detector can correctly flag a compromised device while assigning the wrong family; that is a family error, but not necessarily a false containment decision.

Record the unit of prediction: a syscall window, traffic window, flow, binary execution, device interval, or incident. A million rows from a small set of executions do not represent a million independent malware samples. Report both execution-level and window-level metrics where appropriate.

State whether the task is closed-set classification, unseen-architecture generalization, temporal generalization, or unknown-family detection. None is implied by another. A dataset label called “Unknown” need not mean a deliberately held-out novel family; document how it was assigned and handled.

## 6. Recommended deployment design

| Component | Observations and role | Measurement responsibility |
|---|---|---|
| IoT endpoint | Normal workload; optional instrumentation only in a separately evaluated host-assisted configuration. | Endpoint CPU, RAM, slowdown, telemetry volume, and required privileges. |
| Gateway | Traffic it can actually see; incremental feature extraction, compact classification, alert deduplication, bounded state, and response policy. | End-to-end processing, capacity, packet loss, RAM, and forwarding impact. |
| Server/workstation | Training, validation, model versioning, extensive explanations, error analysis, and controlled retraining. | Training cost and explanation service latency where relevant. |

Use two experimental configurations:

- **Passive gateway:** network features only. This is the primary deployment candidate.
- **Host-assisted or sandbox reference:** PCAP plus SAR and STRACE. This measures what is gained from telemetry unavailable at a passive gateway; it is a reference, not a guaranteed upper bound on predictive performance.

Optional local SHAP explanations may run on the gateway if measured costs permit. Otherwise send the saved feature vector and model version to the server for asynchronous explanation. Never explain a PCAP-only model using syscall features it does not consume.

A gateway also needs an observable traffic path. A routed WAN view may miss traffic switched locally between devices. A bridge, mirrored switch port, or appropriate distributed sensor topology may be necessary. Define how NAT, device identity, DHCP changes, encrypted traffic, and traffic that bypasses the sensor affect coverage.

Moving from sandbox binaries to a live network creates an additional gap: the dataset knows the executable Hash, while a passive gateway normally knows devices and flows. In deployment, group features by an observable identity and time horizon. Do not require the unknown malware binary hash as an input or grouping key for the live service.

## 7. Early detection: a causal evaluation protocol

“Early,” “online,” and “real time” should have explicit meanings. Early describes the point reached in an observation or attack lifecycle. Online describes processing as data arrives. Real-time suitability requires meeting the application's latency and capacity requirements under a stated load.

### 7.1 Establish whether prefixes are recoverable

Before training, inspect the released schema and collection code. Confirm the window width, stride, timestamp semantics, ordering guarantees, process identity, and availability time of each feature. Raw timestamps collected by the sandbox do not guarantee that a transformed Parquet file preserves them.

If order cannot be recovered, an arbitrary first-N-row experiment is not early detection. If only order is known, evaluate ordered-window budgets and avoid conversion to seconds. If only complete-run summaries survive, obtain ordered traces or describe the work as offline detection.

### 7.2 Construct causal inputs

For observation horizon T, use only records whose inputs are available at or before T. Recompute all features from that prefix. Exclude full-flow duration, eventual byte totals, final process lifetime, later packets, future-filled missing values, and final run counts.

For multimodal experiments, align SAR, strace, and traffic by elapsed execution time. Taking the first ten rows independently from all three modalities can expose different durations of execution. A feature should enter a prediction only when its contributing observations have arrived.

Running mean, variance, and maximum can be maintained for growing prefixes with bounded state per feature. Exact rolling-window statistics may require additional history. Document startup behavior: with one observation, a sample standard deviation is undefined unless a specific convention is chosen.

### 7.3 Train for the tested horizon

Proposed grids, subject to actual trace length, are T = 1, 2, 5, 10, 30, 60 seconds or N = 1, 2, 5, 10, 20, 50 ordered windows. These are experimental choices, not published performance targets.

Use either a model per horizon or a single model trained on a balanced set of prefixes. All prefixes of a binary must remain in the same outer split. Compare against applying the original full-run model to prefixes only as a diagnostic baseline; that mismatch may itself explain failures.

Keep short, failed, silent, and dormant executions in the accounting. Report how many samples reach each horizon and how nonreaching samples are handled. Dropping short runs can change the tested population and make a curve look better for unrelated reasons.

### 7.4 Measure alarms and misses together

Define a validation-selected alert policy, potentially requiring repeated evidence. Measure the complete policy on benign and malicious streams; consecutive windows are correlated, so repeated votes are not independent confirmations.

Report recall by each horizon over all relevant malicious executions, not only detected ones. Also report time-to-first valid alert among detected executions, the fraction never detected, and confidence intervals. Where attack-onset labels are available, report detection before the harmful stage. Execution-prefix labels alone do not establish pre-attack detection.

Use an end-to-end accounting model:

`alert delay = evidence collection + feature availability/update + queueing + inference + policy processing`

Add explanation time if the alert or action waits for an explanation. If explanations are asynchronous, report explanation delay separately. Some stages overlap; measure wall-clock end-to-end delay rather than blindly summing component averages.

## 8. Experimental matrix

The following is a proposed design, not completed experimentation.

| Study | Controlled comparisons | Primary outputs |
|---|---|---|
| Baseline reproduction | Current pipeline and exact feature schema, with frozen split manifest. | Macro-F1, MCC, per-class support, confusion matrix. |
| Modality ablation | PCAP, SAR, STRACE, PCAP+SAR, full fusion. | Benefit and cost of each observation source. |
| Early detection | Matched prefixes across horizons and modalities. | Recall-versus-time, false alerts, family F1, detection coverage. |
| Compact models | All features; top 10/20/30/50/100; reduced tree count and depth. | Pareto comparison of quality, model size, RSS, latency, and collection cost. |
| Architecture shift | Leave out ARM, MIPS, MIPSEL, and x86 in turn. | Binary and family metrics per held-out architecture. |
| Adaptation, optional | Zero target labels versus fixed small target training budgets. | Benefit per labeled target execution; untouched target test set. |
| External validity | A compatible network-only task on a second dataset or new benign traces. | Robustness to changed environment and background traffic. |
| Explanation evaluation | Correct cases, benign false alarms, misses, wrong-family cases. | Stability, actionable context, explanation latency. |
| Response evaluation | Alert-only policy versus simulated gated restriction. | False restrictions, missed incidents, response delay, rollback behavior. |

Start with a majority baseline, logistic regression, a shallow decision tree, Random Forest, and LightGBM. Add one network anomaly detector only if it answers a clear research question. A larger model zoo is less valuable than one reliable protocol.

For feature selection, fit the ranking inside training folds. Use a class-balanced aggregation of SHAP magnitudes, inspect per-family rankings, and compare with a cheap alternative such as model gain or permutation importance. Select the feature budget using validation data. The final test data must not choose features, horizons, thresholds, or hyperparameters.

A feature budget is not a collection budget. Twenty retained syscall statistics can still require expensive endpoint tracing. Record which probes, privileges, and collectors remain necessary. Measure total runtime state, including active flows and the language runtime, rather than only the model file.

LightGBM documentation provides controls over tree complexity and training behavior. Treat tree count, leaves, depth, thread count, and the actual inference implementation as experimental variables, not assume that a particular parameter configuration is optimal on ARM. [27]

## 9. Generalization and evaluation integrity

TESSERACT shows how spatial and temporal experimental bias can invalidate optimistic malware classification results. Arp and colleagues catalog recurring security-ML pitfalls, including problems in data handling, baselines, and interpretation. These are methodological foundations, not IoT deployment demonstrations. [16,17]

Recommended controls:

1. Partition by binary Hash or an appropriate execution group before creating prefixes; keep all modalities together. Also inspect duplicate and near-duplicate samples where possible.
2. Keep preprocessing, feature selection, resampling, calibration, and threshold choice within training/validation partitions.
3. Distinguish zero-shot transfer from target-domain adaptation. Even a small target-labeled calibration set changes the experimental claim.
4. Report which classes occur in each architecture. A missing family in source training makes an architecture experiment partly an unknown-class experiment.
5. Preserve natural test prevalence. Training class weights may help, but balancing test data changes operational interpretation.
6. Give uncertainty over independent executions or devices. Bootstrap windows independently only if independence is justified.
7. Document unsuccessful malware execution, missing modalities, and exclusion rules. Missingness can itself reveal labels or architecture.
8. Audit obvious shortcuts: filenames, labels, Hash, capture identifiers, fixed lab addresses, and architecture-specific absent columns.

Cross-architecture failures should be examined by modality and class. Useful proposed diagnostics are syscall semantic grouping, normalized frequencies versus raw counts, architecture-identification baselines, missingness-only baselines, and benign-versus-malware workload comparisons. These diagnose possible shortcuts; they do not establish their cause without further evidence.

If the supplied 0.99 accuracy and approximately 0.70 macro-F1 are confirmed on the same split, report both and show per-class results. Small families need support counts and uncertainty. A small improvement on a handful of examples should not be framed as a stable generalization gain.

## 10. Dataset choices

| Dataset | Useful role | Main interpretation limit |
|---|---|---|
| CIC-YNU-IoTMal [1] | Multimodal sandbox comparison and architecture holdouts. | Sandbox behavior and generated benign programs require external-validity checks. |
| N-BaIoT [3] | Network anomaly baseline for compromised IoT devices. | Device-oriented benign models and attack detection differ from multiclass executable attribution. |
| IoT-23 [19] | Network-only testing with capture/scenario separation. | Contains 20 malicious and three benign captures; many flows do not imply many independent environments. |
| CICIoT2023 [20] | Broader network attack evaluation. | Describes 33 attacks across 105 devices; attack-category labels do not directly match executable-family labels. |
| Additional ordinary benign traces | Test streaming, updates, reboot, DNS churn, management traffic, and load spikes. | Collection conditions and labeling need documentation. |

For cross-dataset evaluation, reconstruct a shared set of causally available features and compatible labels. Training separate models on unrelated feature schemas and comparing their accuracies is not a transfer experiment. If only benign traffic can be collected locally, it still adds value through an external false-alarm test, without proving external malicious recall.

## 11. Explainability as an evaluated component

TreeExplainer supports tractable local feature attribution for tree ensembles and aggregation into a broader picture of model behavior. DeepAID illustrates security-specific explanation and analyst-feedback goals for anomaly detection, although it uses a different modeling setup. [14,15]

Recommended explanation outputs are the predicted class, competing class, score semantics, observation horizon, model version, feature values, reference values, and contributions. Include examples of errors as well as successful alerts.

Evaluate four dimensions:

- **Fidelity and meaning:** Explain the exact deployed model and output space. If a calibrator transforms a score, make clear whether the attribution explains the raw model or the calibrated output.
- **Stability:** Compare top-feature overlap and rankings across folds, seeds, architectures, and neighboring horizons. Correlated features can share or exchange attribution.
- **Cost:** Measure explanation latency and memory independently from prediction. Explain selected alerts rather than automatically explaining every packet.
- **Usefulness:** If claiming faster analyst triage, run a defined task study or case review. A readable plot alone does not demonstrate improved human decisions.

High `wait4` or `send` attribution is evidence about model reliance, not proof of Mirai. A passive network model can only provide network-feature explanations. SHAP's own documentation warns that predictive attributions do not establish causal effects. [26]

An optional extension is cross-modal distillation: a training-time multimodal teacher supervises a PCAP-only student. This is a hypothesis to test, not a promised benefit. Use only training binaries for teacher supervision, compare against a directly trained student, and avoid giving the teacher future observations if the claim concerns early detection.

## 12. Response and confidence

Probability calibration is distinct from classification accuracy. Work by Niculescu-Mizil and Caruana studies calibration for supervised learners including boosted trees. For this project, fit any calibrator on held-out training-domain data and verify calibration and error rates on each deployment condition. [18]

High maximum class probability is not proof that a sample belongs to the training distribution. An abstention option, explicit operating threshold, and measured false-restriction rate are preferable to a generic “high confidence means quarantine” rule.

The base-rate effect can be illustrated without assuming a real deployment prevalence. Suppose 1% of independent assessed cases are malicious, sensitivity is 95%, and benign FPR is 1%. Then precision is:

`(0.95 × 0.01) / [(0.95 × 0.01) + (0.01 × 0.99)] ≈ 49%`.

This hypothetical example explains why balanced benchmark performance does not establish trustworthy automatic blocking. Device-level prevalence and repeated windows complicate the operational calculation further.

Proposed response policy:

| Evidence state | Demonstration behavior |
|---|---|
| Weak, inconsistent, or unsupported input | Record evidence and flag for review. |
| Validated suspicious behavior | Raise one deduplicated incident with explanation and supporting observations. |
| Sustained evidence satisfying the configured operating policy | Simulate a scoped restriction with a recorded reason and expiration. |
| Confirmed incident | Use the device-specific recovery procedure; verify before restoring access. |

NIST SP 800-61r3, finalized in April 2025, provides the broader incident-response framing. RFC 8520 defines Manufacturer Usage Description, a useful reference for expressing intended device communication. MUD is not a malware classifier and does not automatically produce a quarantine playbook. [24,25]

For a Mirai-like incident, preserve relevant evidence, isolate appropriately, determine the affected device and variant, repair the entry point, and restore with approved firmware and credentials. Rebooting an original nonpersistent Mirai infection without addressing exposure does not establish lasting remediation. Ports 23/2323 are historically relevant, but a port-only response does not cover every variant or communication channel. [23]

Do not automatically retrain from every alert or user click. Use confirmed labels, a frozen regression set, versioned models, and rollback. Otherwise a feedback loop can accumulate bad labels or adapt to attacker-generated traffic.

## 13. Edge benchmark and demonstration

Use physical target hardware for hardware-specific latency and resource claims. Record model and extractor versions, processor, RAM, OS, architecture/ABI, power mode, thermal behavior, thread count, and test load. A different ARM board should be named as that board, not presented as a Raspberry Pi substitute with equivalent performance.

Measure:

- Batch-one inference p50/p95/p99, cold start, and explanation latency.
- Capture and feature-update cost, end-to-end alert delay, and queue growth.
- Steady and peak RSS, model bytes, feature-state memory, and log buffers.
- Packet rate, traffic volume, active-flow count, packet drops, and forwarding latency.
- Performance during bursty traffic and long runs, rather than only cached repeated inference.

When physical hardware is unavailable, deliver a compatibility-tested prototype and explicitly identified workstation or emulator measurements. QEMU cannot establish physical CPU timing or power consumption. [21]

A useful replay demonstration loads held-out traces, replays records in verified temporal order, updates bounded feature state, scores the deployed model, records explanations, and simulates containment. Show normal traffic and an error case as well as a successful detection. Include rollback and an audit record.

Use three evidence levels in the report: ordered-record replay, packet replay through the real collector, and live device evaluation. Each tests more of the pipeline. A dashboard fed precomputed feature vectors validates less than live capture and extraction; label the demonstrated level precisely.

## 14. Minimum viable thesis package

Prioritize these deliverables:

1. Frozen data manifest, label policy, grouped splits, and reproduced baseline.
2. PCAP-only versus multimodal ablation.
3. Causal early-detection curves, or a clear finding that the released data cannot support them.
4. Compact-model quality/resource comparison with physical edge measurements when available.
5. Architecture holdouts with separate binary and family metrics.
6. Explanation case study and simulated response evaluated for false restrictions.

Optional work includes few-shot adaptation, cross-modal distillation, and one external malicious dataset. Federated learning, a new deep architecture, live malware collection, and production autonomous remediation are separate projects unless needed to answer a specific research question.

Suggested title: **Early and Explainable IoT Malware Detection at the Edge: Evaluating Observation Time, Telemetry Cost, and Cross-Architecture Generalization.**

Suggested Vietnamese scope statement:

> Đánh giá khả năng phát hiện sớm mã độc IoT từ dữ liệu quan sát theo thời gian; phân tích sự đánh đổi giữa chất lượng phát hiện, khả năng khái quát hóa liên kiến trúc, chi phí thu thập đặc trưng và tài nguyên suy luận trên thiết bị biên; xây dựng nguyên mẫu cảnh báo có giải thích và mô phỏng phản ứng cô lập thiết bị.

The statement should say “trên thiết bị biên thực” only after actual hardware measurements exist. If only ordered windows are available, replace time-based wording with an explicit observation-window budget.

## 15. Sources and reading order

Start with [5], [6], [7], and [11] for the closest architectural and evaluation comparisons; then [2], [3], [8], [16], and [17]. References [9] and [10] were used at publisher/author abstract level; numerical claims from them are deliberately omitted. All reported numbers belong to their authors' experiments and have not been reproduced in this review.

1. Canadian Institute for Cybersecurity, UNB. **CIC-YNU-IoTMal Dataset 2026**; associated paper by Dadkhah et al., *Information Systems*, article 102722 (2026). [Official dataset and collection documentation](https://www.unb.ca/cic/datasets/ynu-iot-2026.html).
2. Mirsky et al. **Kitsune: An Ensemble of Autoencoders for Online Network Intrusion Detection.** NDSS, 2018. [Author manuscript](https://arxiv.org/abs/1802.09089).
3. Meidan et al. **N-BaIoT: Network-based Detection of IoT Botnet Attacks Using Deep Autoencoders.** IEEE Pervasive Computing, 2018. [Author manuscript](https://arxiv.org/abs/1805.03409).
4. Kumar and Lim. **EDIMA: Early Detection of IoT Malware Network Activity Using Machine Learning Techniques.** IEEE WF-IoT, 2019. [Author manuscript](https://arxiv.org/abs/1906.09715).
5. Kumar, Shridhar, Swaminathan, and Lim. **Machine Learning-Based Early Detection of IoT Botnets Using Network-Edge Traffic.** Computers & Security, 2022, article 102693; inspected author manuscript posted 2020. [Manuscript](https://arxiv.org/abs/2010.11453) · [DOI](https://doi.org/10.1016/j.cose.2022.102693).
6. Hafeez, Antikainen, Ding, and Tarkoma. **IoT-KEEPER: Detecting Malicious IoT Network Activity Using Online Traffic Analysis at the Edge.** IEEE TNSM 17(1), 45–59, 2020. [Accepted manuscript](https://pure.tudelft.nl/ws/files/71753550/IoT_KEEPER.pdf) · [DOI](https://doi.org/10.1109/TNSM.2020.2966951).
7. Nguyen, Nguyen, Huynh, and Le. **Realguard: A Lightweight Network Intrusion Detection System for IoT Gateways.** Sensors 22(2), 432, 2022. [Full text](https://pmc.ncbi.nlm.nih.gov/articles/PMC8778231/) · [DOI](https://doi.org/10.3390/s22020432).
8. Javed et al. **Embedding Tree-Based Intrusion Detection System in Smart Thermostats for Enhanced IoT Security.** Sensors 24(22), 7320, 2024. [Institutional full text](https://researchonline.gcu.ac.uk/ws/portalfiles/portal/95902773/95900656.pdf) · [DOI](https://doi.org/10.3390/s24227320).
9. Deng et al. **Enimanal: Augmented Cross-Architecture IoT Malware Analysis Using Graph Neural Networks.** Computers & Security 132, 103323, 2023. [Publisher record](https://www.sciencedirect.com/science/article/abs/pii/S016740482300233X) · [DOI](https://doi.org/10.1016/j.cose.2023.103323).
10. **MDABP: A Novel Approach to Detect Cross-Architecture IoT Malware Based on PaaS.** Sensors 23(6), 3060, 2023. [Article](https://pmc.ncbi.nlm.nih.gov/articles/PMC10051615/) · [DOI](https://doi.org/10.3390/s23063060).
11. Zhang, Xing, Guo, and Li. **Evaluation Pitfalls and Multimodal Baselines for the CIC-YNU-IoTMal2026 IoT Malware Dataset.** Research Square preprint, posted August 26, 2026. The cover title contains an unexpanded dataset macro; the manuscript title resolves it. [DOI/version](https://doi.org/10.21203/rs.3.rs-10427932/v1) · [Reviewed PDF](https://assets-eu.researchsquare.com/files/rs-10427932/v1_covered_3edcda42-7946-4c30-8914-470a36a4de32.pdf).
12. Lyon, Saeedizade, and Sengupta. **Benchmarking Machine Learning Models for IoT Malware Detection under Data Scarcity and Drift.** Author manuscript states acceptance at IEEE CCNC 2026. [Manuscript](https://arxiv.org/html/2601.18736v1).
13. Korba, Diaf, and Ghamri-Doudane. **AI-Driven Fast and Early Detection of IoT Botnet Threats: A Comprehensive Network Traffic Analysis Approach.** arXiv, 2024. [Manuscript record](https://arxiv.org/abs/2407.15688).
14. Lundberg et al. **From Local Explanations to Global Understanding with Explainable AI for Trees.** Nature Machine Intelligence 2, 56–67, 2020. [Full text](https://pmc.ncbi.nlm.nih.gov/articles/PMC7326367/) · [DOI](https://doi.org/10.1038/s42256-019-0138-9).
15. Han et al. **DeepAID: Interpreting and Improving Deep Learning-based Anomaly Detection in Security Applications.** ACM CCS, 2021. [Author manuscript](https://arxiv.org/abs/2109.11495).
16. Pendlebury et al. **TESSERACT: Eliminating Experimental Bias in Malware Classification across Space and Time.** USENIX Security, 2019. [Proceedings page](https://www.usenix.org/conference/usenixsecurity19/presentation/pendlebury).
17. Arp et al. **Dos and Don'ts of Machine Learning in Computer Security.** USENIX Security, 2022. [Proceedings page](https://www.usenix.org/conference/usenixsecurity22/presentation/arp).
18. Niculescu-Mizil and Caruana. **Predicting Good Probabilities with Supervised Learning.** ICML, 2005. [Proceedings PDF](https://icml.cc/Conferences/2005/proceedings/papers/079_GoodProbabilities_NiculescuMizilCaruana.pdf).
19. Stratosphere Laboratory. **IoT-23: A Labeled Dataset of Malware and Benign IoT Traffic.** 2020. [Official dataset](https://www.stratosphereips.org/datasets-iot23).
20. Canadian Institute for Cybersecurity, UNB. **CIC IoT Dataset 2023.** [Official dataset](https://www.unb.ca/cic/datasets/iotdataset-2023.html).
21. QEMU project. **TCG Instruction Counting.** Technical documentation, accessed October 2, 2026. [Documentation](https://www.qemu.org/docs/master/devel/tcg-icount.html).
22. Chaignon. **strace --seccomp-bpf: A Look Under the Hood.** FOSDEM, 2020. [Developer presentation and abstract](https://archive.fosdem.org/2020/schedule/event/debugging_strace_bpf/).
23. Antonakakis et al. **Understanding the Mirai Botnet.** USENIX Security, 2017. [Proceedings PDF](https://www.usenix.org/system/files/conference/usenixsecurity17/sec17-antonakakis.pdf).
24. NIST. **SP 800-61 Rev. 3: Incident Response Recommendations and Considerations for Cybersecurity Risk Management: A CSF 2.0 Community Profile.** Final, April 2025. [Official publication](https://csrc.nist.gov/pubs/sp/800/61/r3/final).
25. Lear, Droms, and Romascanu. **Manufacturer Usage Description Specification.** RFC 8520, March 2019. [RFC Editor](https://www.rfc-editor.org/rfc/rfc8520).
26. SHAP documentation. **Be Careful When Interpreting Predictive Models in Search of Causal Insights.** [Official guidance](https://shap.readthedocs.io/en/latest/example_notebooks/overviews/Be%20careful%20when%20interpreting%20predictive%20models%20in%20search%20of%20causal%20insights.html).
27. LightGBM documentation. **Parameters Tuning.** Accessed October 2, 2026. [Official documentation](https://lightgbm.readthedocs.io/en/stable/Parameters-Tuning.html).

---

## Phụ lục A. Đối chiếu review với repo (2026-10-20)

Review viết khi chưa xem repo. Bảng dưới đọc code tại commit `dfe6d85`. **Chưa chạy lại trên dữ liệu thật** (container không có `dataset/`, `outputs/`), nên mọi con số 0,99 / 0,70 / 0,28 / 0,58 vẫn là số do nhóm báo, chưa tái lập.

### A1. Giả định của review đã được code xác nhận

| Mục review | Code thực tế | Kết luận |
|---|---|---|
| §1 Dataset là CIC-YNU-IoTMal, 4 kiến trúc, 3 nguồn | `config.py`: `ARCHITECTURES = ["ARM","MIPS","MIPSEL","x86"]`, đọc `sar/pcap/strace.parquet` | Đúng |
| §4 dòng 1, §7 "thống kê cả phiên" | `data_loader.aggregate_by_hash` (SAR, PCAP) và `aggregate_strace_streaming` (STRACE) gộp mean/std/max trên **mọi dòng** của mỗi Hash → 1 dòng/Hash | Đúng: mô hình cây hiện tại là phát hiện **ngoại tuyến** |
| §5 đơn vị dự đoán | Mô hình cây chấm 1 dòng = 1 Hash (mức lần chạy), không phải mức cửa sổ | Đúng, nên ghi rõ trong báo cáo |
| §9.1 chia theo Hash | `preprocess.split_by_hash` chia 80/20 theo Hash, stratify, ghi `split.json` + `split_id`; LSTM dùng lại | Đúng |
| §9.2 fit tiền xử lý trên train | `preprocess.fit_transform` chỉ học mean/NZV/nhãn trên train; SMOTE chỉ trên train | Đúng (sửa ở `ac12549`) |
| §8 MCC, báo cáo theo lớp | `evaluate.evaluate_model` có MCC, kappa; `print_full_report` in theo lớp | Đúng |
| §5 nhãn "Unknown" | `config.DROP_LABELS` loại Unknown trước khi train | Đúng, nhưng chưa ghi số lượng bị loại vào kết quả (xem A2) |

### A2. Lỗ hổng review chỉ ra mà code hiện tại **chưa** xử lý

| # | Mục review | Vị trí | Vấn đề | Đề xuất |
|---|---|---|---|---|
| 1 | §8 "feature selection inside training folds", §9.2 | `shap_explain.py:275`, `feature_importance_analysis.py`; `README.md:274` | SHAP và permutation importance tính trên **`X_test`**. README đề xuất lấy top 30–50 đặc trưng từ SHAP → nếu làm vậy là dùng tập test để chọn đặc trưng (rò rỉ) | Tách validation từ train (theo Hash), xếp hạng đặc trưng trên train/validation; SHAP trên test chỉ để báo cáo |
| 2 | §4 dòng 1.923, §5 | `evaluate.evaluate_target_attack` | `fp` đếm mọi lớp bị đoán thành Mirai, không tách lành tính và họ khác | Thêm đếm `fp_benign` / `fp_other_family` từ ma trận nhầm lẫn (báo cáo tổng hợp bước 1 đã ghi nhưng code chưa làm) |
| 3 | §9.4 | `cross_architecture_test.build_train_test_by_architecture` | Lớp chỉ có ở kiến trúc test bị loại (có in cảnh báo) nhưng **không ghi vào CSV**; không ghi mỗi kiến trúc có những lớp nào | Ghi `n_dropped`, danh sách lớp bị loại, phân bố lớp theo kiến trúc vào `cross_architecture_overall.csv` |
| 4 | §9.7, §9.8 thiếu cột theo kiến trúc | `data_loader.load_tabular_dataset` (concat outer), `preprocess.transform` (reindex + điền mean train) | Cột chỉ có ở một số kiến trúc (VD số core CPU trong SAR) bị điền mean train → mẫu kiến trúc lạ có giá trị "trung bình" giả; cột chỉ có ở test bị bỏ. Đây chính là "missing columns" mà §4 nói có thể là nguyên nhân sụp đổ chéo kiến trúc | Thử baseline "chỉ dùng chỉ báo thiếu cột" và baseline "đoán kiến trúc" (§9); báo số cột bị điền/bỏ cho mỗi lần giữ lại |
| 5 | §9.7 thiếu nguồn | `data_loader.load_tabular_dataset_single_arch` | Ghép SAR+PCAP+STRACE bằng **inner join**: Hash thiếu 1 nguồn bị loại im lặng, không đếm | In và lưu số Hash bị loại theo nguồn × lớp × kiến trúc |
| 6 | §7.2 "startup behavior" của std | `aggregate_by_hash` dùng `std` của pandas (ddof=1); `aggregate_strace_streaming` dùng std tổng thể (ddof=0) | Hai quy ước std khác nhau trong cùng vector đặc trưng; Hash chỉ có 1 dòng SAR/PCAP cho std = NaN rồi bị điền mean | Chọn 1 quy ước, ghi vào `feature_contract.json` — bắt buộc trước khi xuất sang C hoặc tính đặc trưng theo tiền tố |
| 7 | §7.1 thứ tự cửa sổ | `train_lstm.build_call_sequences_streaming` | LSTM lấy 30 dòng **đầu tiên theo thứ tự file**, chưa xác nhận đó là thứ tự thời gian (JOURNAL 2026-10-20 đã ghi câu hỏi mở). STRACE không có cột thời gian | Trước E1: xác nhận thứ tự/bước nhảy cửa sổ với tác giả dataset; nếu không xác nhận được thì E1 chỉ báo theo "số cửa sổ", không theo giây |
| 8 | §9.6 độ bất định | `evaluate.py` | Không có khoảng tin cậy; lớp hiếm chỉ vài Hash | Bootstrap theo Hash cho macro-F1 và F1 từng lớp |
| 9 | §8 baseline | `train_tree_models.py` | Chỉ có RF/XGBoost/LightGBM (+LSTM); chưa có baseline đa số, hồi quy logistic, cây nông | Thêm 3 baseline rẻ này vào cùng `split.json` |
| 10 | §9.1 trùng Hash giữa kiến trúc | `cross_architecture_test.py` | Không kiểm tra Hash có xuất hiện ở cả kiến trúc train và test (`split_by_hash` có tính đến, script chéo kiến trúc thì không) | Kiểm `set(train.Hash) & set(test.Hash)` và in ra |

### A3. Chỗ cần sửa trong báo cáo tổng hợp (không sửa trong lần này)

- **Mục 4, dòng "Mirai ngủ… 87,1% bị bỏ sót [Research Square]"**: review [11] tóm tắt cùng preprint là bài toán **nhị phân** và không thấy điểm bị thổi phồng do chia theo dòng, không nhắc con số 87,1%. Cần mở lại PDF [11] để kiểm con số trước khi trích.
- **Mục 5 E1**: lưới N của báo cáo ({1,2,3,5,10,20,50,100}) gần với review §7.3; review thêm yêu cầu **train riêng cho từng tầm quan sát** và báo cáo số mẫu đạt tới từng N — nên bổ sung.
- **Mục 5b, "Mirai nằm trong RAM: khởi động lại…"**: review §4 và §12 nhắc không biến "reboot" thành quy tắc chung cho mọi biến thể; giữ kịch bản nhưng ghi rõ là cho Mirai gốc [23].
- **Mục 10 bước 2**: "chọn top-K theo SHAP" phải nói rõ tính trên train/validation (A2 #1).
