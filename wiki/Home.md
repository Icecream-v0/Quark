# Welcome to the Quark (hch) Official Wiki!

Welcome to the central information portal for **Quark (hch)** — the minimal, lightning-fast AI coding agent.

Quark is engineered in self-contained C11 to be ultra-lightweight, extremely token-efficient, and zero-dependency. Whether you are a developer looking to deploy local models, an agent enthusiast exploring modular skills, or an enterprise operator scaling multi-agent swarms, this wiki covers everything you need.

## Central Documentation Index

1. **[Model Setup and Custom Providers](Model-Setup-and-Custom-Providers)**
   Configure local LLMs (Ollama, LM Studio, llama.cpp) and OpenAI-compatible API routers (Groq, OpenRouter, DeepSeek) with zero fuss.
2. **[Creating and Sharing Modular Skills](Creating-and-Sharing-Modular-Skills)**
   Extend Quark's intelligence dynamically by writing loadable skill files in simple markdown format.
3. **[MCP Integration Guide](MCP-Integration-Guide)**
   Connect standard Model Context Protocol (MCP) servers (SQLite, memory, filesystem, search) directly to Quark.
4. **[Advanced Shell Wizardry and Hooks](Advanced-Shell-Wizardry-and-Hooks)**
   Automate linters, formatters, and Git operations using PreToolUse and PostToolUse settings hooks.

## Quick Start Cheat Sheet

```sh
# First run asks for your API key once and configures your environment
hch

# Switch active modes directly inside the TUI
/mode ask   # pure strategy, zero side effects
/mode plan  # read-only research & steps formulation
/mode build # full write, edit, and execution privileges
```

## Get Involved!

We are a rapidly growing open-source community. Jump in and help us make Quark even better:
- Be sure to read our **[Contributing Guidelines](https://github.com/user/hch/blob/main/CONTRIBUTING.md)**.
- Adopt a community issue or submit custom skills to our central registry.
- Join the discussions and help shape the next major release!
