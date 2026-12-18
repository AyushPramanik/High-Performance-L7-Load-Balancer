# Benchmark protocol

No throughput or latency comparison has been measured yet. Correctness integration tests are not performance benchmarks.

Use a Release build, dedicated Linux load generator and identical backend processes for this proxy, NGINX and HAProxy. Record commit, compiler, dependency versions, CPU model, core count, RAM, kernel, NIC, power policy, socket limits and exact proxy configurations. Keep worker counts, connection limits, timeouts, access logging and downstream/upstream keep-alive behavior equivalent. The current proxy has no upstream pooling; explicitly report that difference rather than implying equivalence to pooled competitors.

Use fixed response sizes of 64 B, 1 KiB and 64 KiB; GET and POST workloads; concurrency 1, 16, 64, 256 and 1024. Warm up for 15 seconds and run at least five 60-second trials. Publish every raw result, including errors. Use wrk for closed-loop throughput, wrk2 for fixed arrival rates and coordinated-omission-aware latency, and k6 for functional failure scenarios. Do not compare wrk latency directly with wrk2 open-loop latency without explaining the difference.

Example commands against a running listener:

```sh
wrk -t4 -c64 -d60s --latency http://127.0.0.1:8080/payload
wrk2 -t4 -c64 -d60s -R10000 --latency http://127.0.0.1:8080/payload
k6 run benchmarks/scenarios/smoke.js
```

Capture RPS, p50/p95/p99 latency, status/transport errors, CPU and peak RSS for the proxy and backends separately. For fault tests, kill one backend mid-run, record first-error and recovery timestamps, restore it and observe traffic distribution. Until active health checks exist, this implementation will continue selecting the failed backend; report that behavior honestly.

Store actual outputs and environment manifests under `benchmarks/results/`. Do not populate it with example numbers.
