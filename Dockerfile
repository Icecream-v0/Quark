# hch — tiny all-in-one AI agent, containerized (~15 MB image)
#   docker build -t hch .
#   docker run -p 8462:8462 -e ANTHROPIC_API_KEY=sk-… hch gui --host 0.0.0.0 --no-open
FROM debian:trixie-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends \
      gcc make libcurl4-openssl-dev curl ca-certificates \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY . .
RUN make

FROM debian:trixie-slim
RUN useradd -r -m hch
COPY --from=build /src/hch /usr/local/bin/hch
USER hch
WORKDIR /home/hch
EXPOSE 8462
# default: TUI. For the browser GUI:  hch gui --host 0.0.0.0
ENTRYPOINT ["hch"]
