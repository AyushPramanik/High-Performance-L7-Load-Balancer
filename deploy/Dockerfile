FROM ubuntu:24.04 AS build
RUN apt-get update \
    && apt-get install -y --no-install-recommends g++ cmake make libboost-all-dev libyaml-cpp-dev libspdlog-dev libgtest-dev python3 \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src

COPY . .

RUN cmake -S . -B build-docker -DCMAKE_BUILD_TYPE=Release \
    && cmake --build build-docker -j2 \
    && ctest --test-dir build-docker --output-on-failure

FROM ubuntu:24.04

RUN apt-get update \
    && apt-get install -y --no-install-recommends libyaml-cpp0.8 libspdlog1.12 libfmt9 \
    && rm -rf /var/lib/apt/lists/* \
    && useradd --system --uid 10001 proxy

COPY --from=build /src/build-docker/loadbalancer /usr/local/bin/loadbalancer
COPY --from=build /src/build-docker/example_backend /usr/local/bin/example_backend
COPY config/loadbalancer.yaml /etc/loadbalancer.yaml

USER 10001
EXPOSE 8080
ENTRYPOINT ["loadbalancer"]
CMD ["/etc/loadbalancer.yaml"]
