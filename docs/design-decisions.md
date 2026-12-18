# Design decisions

- Coroutines make ownership and sequential HTTP processing explicit while retaining asynchronous socket operations. Shared ownership is limited to asynchronous lifetimes; immutable backend configuration and atomic observations are shared across strands.
- Full buffering provides straightforward framing correctness and deterministic per-message bounds. This increases first-byte latency and memory use for large bodies. Streaming requires a separate backpressure and trailer design.
- Upstream sockets are not reused yet. This avoids presenting a naive idle-socket cache as a robust pool. A later pool must bound idle and leased connections, expire idle sockets, preserve executor ownership and avoid replay after partial writes.
- No retries are enabled. A connection reset does not establish that an application did not process the request. Future retries should be restricted to failures before sending any request bytes and should have an attempt and time budget.
- Parser limits and connection admission bound individual resources, not total process RSS. Operator-selected limits must fit available memory.
- Health eligibility is an atomic scheduler input. Automatic active/passive transitions remain a separate milestone and are not claimed by the current implementation.
- OpenSSL and prometheus-cpp are declared for the requested future stack but have no runtime integration yet. Metrics quantiles will be computed from histograms in PromQL, not fabricated from an EWMA.
