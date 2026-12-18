# C++20 L7 load balancer

An asynchronous HTTP/1.1 reverse proxy built directly on Boost.Asio and Boost.Beast. This repository currently implements the functional proxy and scheduling milestones. It is a systems engineering project, not a production-ready edge proxy.

```mermaid
flowchart LR
    Clients --> Listener[Asio listener]
    Listener --> Sessions[Per-connection strands]
    Sessions --> Parser[Bounded Beast HTTP parsers]
    Parser --> Policy[Atomic routing policy]
    Policy --> Backends[Asynchronous upstream TCP connections]
    Backends --> Sessions
```

## Implemented

- C++20, CMake, Conan dependency manifest, YAML configuration, spdlog event logs.
- Asio coroutine listener and configurable worker pool; no thread per request.
- Persistent downstream HTTP/1.1 connections and sequential pipelined requests.
- Bounded buffered bodies, chunked decoding, normalized outgoing framing, header limits, HEAD semantics, hop-by-hop field removal, replacement of untrusted forwarding fields.
- One upstream deadline spanning connect/write/read, downstream request and write deadlines, connection admission limits, bounded shutdown drain.
- Round robin, weighted round robin, least active requests, power of two choices, consistent hashing, and EWMA latency-aware routing.
- Atomic health eligibility and request/connection/completion/error/latency counters.
- GoogleTest unit tests and real TCP Python integration tests; ASan/UBSan and TSan build presets.

## Build

Requires CMake 3.24+, a C++20 compiler, Python 3 for integration tests, and dependencies in `conanfile.txt`.

Conan workflow (Conan 2):

```sh
conan profile detect
conan install . --output-folder=build-conan --build=missing -s build_type=Release
cmake -S . -B build-release -DCMAKE_TOOLCHAIN_FILE=build-conan/build/Release/generators/conan_toolchain.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-release -j4
ctest --test-dir build-release --output-on-failure
```

The Conan manifest is provided; local validation used installed Homebrew dependencies rather than the Conan resolution path. Alternatively, install Boost, yaml-cpp, spdlog, and GoogleTest from your system package manager. On macOS:

```sh
brew install boost yaml-cpp spdlog googletest
cmake --preset dev
cmake --build --preset dev -j4
ctest --preset dev
```

On Linux, pass the system dependency prefix to CMake as needed. The development preset includes `/opt/homebrew` as a search hint, not a required toolchain.

## Run

In separate terminals:

```sh
./build/example_backend 8081 backend-a
./build/example_backend 8082 backend-b
./build/loadbalancer config/loadbalancer.yaml
curl -v http://127.0.0.1:8080/hello
```

Validate configuration without opening sockets:

```sh
./build/loadbalancer config/loadbalancer.yaml --validate-config
```

Configuration example:

```yaml
address: 127.0.0.1
port: 8080
workers: 4
algorithm: round_robin
max_connections: 4096
body_limit: 1048576
header_limit: 16384
timeout_ms: 5000
shutdown_timeout_ms: 10000
backends:
  - { id: a, address: 127.0.0.1, port: 8081, weight: 1 }
  - { id: b, address: 127.0.0.1, port: 8082, weight: 2 }
```

Algorithm values: `round_robin`, `weighted_round_robin`, `least_requests`, `p2c`, `consistent_hash`, `adaptive`. Consistent hashing uses the exact request target, including its query string. Weights apply to weighted round robin and adaptive routing. Weighted round robin uses contiguous slots, which gives the configured distribution but can produce bursts. Scheduling reads atomic counters; selection and request accounting are separate, so least-request routing is approximate under concurrency.

`SIGINT` or `SIGTERM` stops admission, closes idle reads, allows active requests to finish, and cancels remaining sessions after `shutdown_timeout_ms`.

## Tests

```sh
cmake --preset asan
cmake --build --preset asan -j4
ctest --preset asan
# Separate build; do not combine TSan and ASan:
cmake --preset tsan
cmake --build --preset tsan -j4
ctest --preset tsan
```

Integration tests need permission to bind local TCP ports. TSan availability depends on compiler/platform support. CI builds Linux debug, release, and sanitizer variants.

## Current limits and next milestones

Bodies are fully buffered up to `body_limit` per direction. Memory therefore grows with concurrency and configured limits. Backends must be numeric IP addresses; the original Host is preserved. Only HTTP/1.1 origin-form targets are accepted. CONNECT, upgrades, HTTP/2, TLS and `Expect` handshakes are unsupported. `Expect` receives 417. TLS is not enabled merely because OpenSSL is declared in the dependency manifest.

Each request currently opens a new upstream connection. There is no automatic retry, avoiding replay of potentially processed requests. All backends start eligible; health flags are scheduler inputs, with no automatic health probes yet. `max_backend_connections`, health settings and `metrics_port` are reserved configuration fields and currently have no runtime effect. No metrics listener exists yet. Request counters currently measure upstream attempts, not all malformed or rejected client traffic. Logs use event fields but are not JSON.

Remaining work: active/passive health management, circuit breakers, connect-only failover, per-backend connection limits and pooling, streaming, Prometheus export and Grafana, immutable runtime reloads, status endpoint and tested TLS termination. The Conan manifest lists planned OpenSSL and prometheus-cpp dependencies; current CMake targets only link dependencies used by implemented features.

See [architecture](docs/architecture.md), [design decisions](docs/design-decisions.md), and [benchmark methodology](docs/benchmarks.md). No comparative performance results are claimed.

## Container demo

```sh
docker compose -f deploy/docker-compose.yml up --build
```

The example backends share the proxy network namespace so configuration can use numeric loopback addresses. Startup order is not health readiness; wait for both backends before sending traffic. Docker build/Compose have not been validated locally. The runtime uses a non-root user.
