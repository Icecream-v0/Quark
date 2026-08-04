# Contributing to hch (Quark)

We are thrilled that you want to contribute to `hch` (Quark)! This document outlines the build paths, testing matrix protocols, code style, and procedures for submitting pull requests.

## Development Ecosystem Setup

Quark is written in pure C11 and has **zero external package manager dependencies** (no `npm install`, no `cargo`, no third-party package trees).

### Prerequisites
Ensure your local host has standard compiler toolchains:
- Linux: `gcc` / `clang`, `make`, `libcurl4-openssl-dev`, `libssl-dev`
- Windows: `mingw-w64` or Zig compiler (`zig cc`)
- macOS: Apple Xcode command line tools

### Building Quark

```sh
# 1. Shipping build (statically linked, optimized, minimal)
make

# 2. Fast developer build (links dynamically to system libcurl)
make dynamic

# 3. Native Windows build (using mingw)
make windows
```

## Local LLM Setup (No API Key Required)

You can run `hch` entirely locally using providers like Ollama, LM Studio, or llama.cpp:

1. Start your local Ollama or compatibility server:
   ```sh
   ollama run qwen2.5-coder:7b
   ```
2. Configure environment variables pointing to your local OpenAI-compatible endpoint:
   ```sh
   export OPENAI_BASE_URL=http://localhost:11434/v1
   export OPENAI_API_KEY=local
   export OPENAI_MODEL=qwen2.5-coder:7b
   ```
3. Run hch in OpenAI mode:
   ```sh
   hch -p openai
   ```

## Test Integrity Checks

Always make sure all tests pass before making pull requests.

```sh
# Run the internal unit tests (143+ selftests)
make test

# Run the complete end-to-end integration checks
bash tests/matrix.sh
```

Ensure your changes compile cleanly under both `gcc` and `clang` with `-Wall -Wextra`, and compile/exit with code 0.
