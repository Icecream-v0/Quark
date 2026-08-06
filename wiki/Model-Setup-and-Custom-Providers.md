# Wiki: Model Setup and Custom Providers

Quark's unified message abstraction allows it to speak to Anthropic, OpenAI, or any OpenAI-compatible API seamlessly. This guide covers how to set up local, cloud, and speculative models.

## Local Offline Execution

To run Quark 100% locally and privately, set up an OpenAI-compatible server.

### 1. Ollama
Start Ollama with your chosen coding model (we highly recommend `qwen2.5-coder:7b` or `deepseek-coder`):
```sh
ollama run qwen2.5-coder:7b
```

Configure your environment to route calls to Ollama:
```sh
export OPENAI_BASE_URL=http://localhost:11434/v1
export OPENAI_API_KEY=local
export OPENAI_MODEL=qwen2.5-coder:7b
```

### 2. LM Studio
1. Launch LM Studio, download a GGUF model, and navigate to the **Local Server** tab.
2. Select the model, click **Start Server** (typically runs on `http://localhost:1234/v1`).
3. Set your environment:
   ```sh
   export OPENAI_BASE_URL=http://localhost:1234/v1
   export OPENAI_API_KEY=lm-studio
   export OPENAI_MODEL=your-loaded-model-id
   ```

Launch hch with the `-p openai` flag:
```sh
hch -p openai
```

## Cloud API Providers

If you prefer state-of-the-art hosted intelligence, specify your credentials:

### 1. Anthropic (Official)
```sh
export ANTHROPIC_API_KEY=your_api_key_here
hch -p anthropic -m claude-3-5-sonnet
```

### 2. DeepSeek (Cloud)
```sh
export OPENAI_BASE_URL=https://api.deepseek.com/v1
export OPENAI_API_KEY=your_deepseek_api_key
export OPENAI_MODEL=deepseek-coder
hch -p openai
```

### 3. OpenRouter
```sh
export OPENAI_BASE_URL=https://openrouter.ai/api/v1
export OPENAI_API_KEY=your_openrouter_api_key
export OPENAI_MODEL=anthropic/claude-3.5-sonnet
hch -p openai
```

## Configuration Persistence

Rather than setting environment variables on every terminal launch, save them permanently in your config file:

```sh
# File: ~/.hch/config (chmod 600)
OPENAI_BASE_URL=http://localhost:11434/v1
OPENAI_API_KEY=local
OPENAI_MODEL=qwen2.5-coder:7b
```
