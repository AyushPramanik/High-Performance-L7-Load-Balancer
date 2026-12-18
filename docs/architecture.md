# Networking and ownership

The main thread creates an io_context, immutable configuration, backend pool and listener. A fixed number of jthreads run the same context. Every accepted socket receives its own strand; its coroutine owns all HTTP messages and parser buffers until each composed asynchronous operation completes. The coroutine retains the session, which retains the server implementation. The session registry holds weak references and has a short mutex-protected admission path.

Sessions process one request at a time. Beast enforces request framing and explicit body/header limits. A persistent downstream buffer retains bytes belonging to the next pipelined request. The proxy removes Connection-nominated and standard hop-by-hop fields, decodes incoming chunking, and generates Content-Length for buffered outgoing messages. HEAD responses retain upstream representation length without sending a body. Informational upstream responses are bounded to eight; upgrades are rejected.

The original Host is forwarded. Forwarded and X-Forwarded-* fields are removed and the direct peer address becomes X-Forwarded-For. This assumes a direct client-facing deployment; there is no trusted-proxy chain configuration.

Backend definitions and policy structures never change after construction. Relaxed atomic cursors distribute selections; atomic counters provide approximate concurrent scheduling inputs. The consistent-hash ring uses stable FNV-1a virtual nodes, skips unhealthy members and restores ownership when they recover. This is affinity, not an adversarially secure partitioning scheme.

Downstream header/body reads share one deadline. Upstream connect/write/read share one independent deadline. Downstream response writing has its own deadline. These are absolute operation deadlines, not idle byte-progress timeouts. An idle downstream read is closed on shutdown; an active transaction drains until completion or the shutdown deadline. Socket cancellation is dispatched through its strand.

No DNS, disk I/O or synchronous upstream I/O occurs on request workers. Logging sinks can still block, so production logging throughput must be profiled before making latency claims.
