# Enikk

![Enikk monitoring a live dual-GPU training and multi-agent workload](docs/live-screenshot.jpg)

Enikk is a native C++ / Qt Quick desktop app for Omarchy that visualizes your live local ML stack across multiple GPUs: what models are loaded on which GPU, which agents, pipelines, and training jobs are talking to which model servers, what happened over the last 30 minutes, and the actual prompts, reasoning, and streaming responses flowing between them.

<details>
<summary>Demo mode preview (synthetic multi-model stack + inspector)</summary>

![Enikk multi-GPU ML topology, rolling timeline, and prompt/response inspector](docs/screenshot.png)

</details>

## Features

- **Four zero-scroll hardware views (`GPU` | `Storage` | `RAM` | `All`)**:
  - **GPU**: VRAM-proportional GPU bays, VRAM-scaled process cards (including single-PID multi-GPU splits across 2+ GPUs), live per-process SM% + Mem BW% usage graphs, and animated caller → callee connection curves.
  - **Storage**: Live read/write throughput waveforms, busy %, queue depth, NVMe temperatures, capacity bars, and model-file attribution across all physical drives (NVMe, SATA/USB SSD, HDD — resolving through LUKS/`dm-crypt`).
  - **RAM**: System RAM, Page Cache (`mmap`'d model weights), and Swap/ZRAM breakdown with dual live waveforms (`RAM / Cache` and `Disk→RAM Load / Swap`) plus proportional Host RAM process cards (`Anon` vs `mmap` vs `Swap`, `LOADING` badges, and direct `SIGKILL`).
  - **All**: Unified 3-stage hardware dataflow pipeline (`Storage → RAM & Agents → GPUs`) with live drive-to-process streaming arrows alongside traffic and multi-GPU split bridges.
- **Zero-config multi-GPU topology**: Adapts automatically to any GPU layout — 1, 2, 4, or 8+ NVIDIA GPUs via dynamic NVML (`libnvidia-ml.so.1`), AMD GPUs via Linux `amdgpu` DRM sysfs (including hybrid NVIDIA + AMD rigs), or CPU-only hosts — and scales cleanly to any window size without scrolling. Reads `/proc` process trees, systemd cgroup unit labels, and detected model weights (CLI flags, open FDs, and memory-mapped `.gguf` / `.safetensors` / `.onnx` / `.pt` files), while hiding desktop browser/compositor GPU noise behind a toggle (`D`).
- **Per-model live usage graphs**: Every card embeds a live utilization waveform — full SM% (solid) + Memory Bandwidth% (dashed) telemetry charts with gridlines and peak readouts on spacious GPU cards, inline sparklines on compact GPU cards, and CPU% sparklines on host agents — so you can tell at a glance which model is driving GPU load.
- **Live connection graph**: Queries Linux `NETLINK_SOCK_DIAG` (`AF_INET`, `AF_INET6`, `AF_UNIX`, and `tcp_info` byte counters) without root to render animated caller → callee curves with live throughput pulses, 60-second decay trails, and dashed parent-child spawn edges. Switch the **Agents & Clients** lane between **Left** and **Bottom** (`L`), toggle the side inspector (`I`), and clean up VRAM directly with two-step armed `SIGKILL` / `SIGTERM`.
- **30-minute rolling activity timeline**: Synchronized per-GPU VRAM/SM% waveforms, model load/unload residency spans, and clickable prompt/call markers (`5m` / `15m` / `30m`).
- **Prompts & responses capture (3 modes)**:
  1. **Zero-config loopback capture (`enikk-tap`)**: Passively captures plaintext local HTTP/1.1, chunked, and SSE streaming payloads on `lo` across all local ML ports (OpenAI, `llama-server`, vLLM, Ollama, Anthropic, ComfyUI, TTS). Grant `CAP_NET_RAW` once:
     ```sh
     sudo setcap cap_net_raw=ep /usr/lib/enikk/enikk-tap
     ```
     *(Or on a local dev build: `sudo setcap cap_net_raw=ep build/enikk-tap`.)*
  2. **Built-in unprivileged Tap Proxy**: Click **Tap Proxy** on any discovered server port (or launch with `--proxy 18004=127.0.0.1:8004`) to inspect full prompts, thinking blocks, and streaming SSE responses immediately without `setcap`.
  3. **Python tracing SDK (`sdk/enikk_trace.py`)**: Zero-dependency client over `$XDG_RUNTIME_DIR/enikk.sock` for custom training scripts that dynamically load/unload sub-models and call external/local LLMs:
     ```python
     from enikk_trace import EnikkClient

     enikk = EnikkClient()
     with enikk.loaded_model("critic-0.6b", gpu=0, vram_mb=720, tag="critic"):
         enikk.stage("rollout", detail="step 412")
         with enikk.trace_call(target="llm-server", dst_port=8004, model="Reasoning-32B", prompt=prompt) as call:
             reply = call_llm(prompt)
             call.set_response(reply)
     ```
- **Omarchy-native**: Follows your live Omarchy theme (`colors.toml`), Hyprland window rounding (`decoration:rounding`), and desktop language live.

## Build, Test, and Install

```sh
./bin/build        # Compiles build/enikk and build/enikk-tap
./bin/test         # Runs the offscreen Qt Test suite
./bin/install      # Builds and installs the Arch package (adds Enikk to the launcher)
```

### CLI usage

```sh
enikk                                 # Launch live GUI
enikk --demo                          # Launch GUI with synthetic multi-GPU demo data
enikk --proxy 18004=127.0.0.1:8004    # Start with a pre-configured unprivileged tap proxy
enikk snapshot --json                 # Headless JSON snapshot of GPUs, processes, and edges
```

## Keyboard Shortcuts

| Key | Action |
| --- | --- |
| `Space` | Pause / resume live telemetry capture |
| `R` | Force immediate refresh |
| `Ctrl+1..4` | Switch between **GPU**, **Storage**, **RAM**, and **All** views |
| `V` | Cycle through **GPU**, **Storage**, **RAM**, and **All** tabs |
| `1` / `2` | Switch between **Inspect** and **Prompts & Responses** tabs |
| `D` | Show / hide desktop & browser GPU processes |
| `S` | Show / hide parent-child spawn edges |
| `L` | Switch **Agents & Clients** bar between **Left** and **Bottom** |
| `T` | Toggle bottom rolling activity timeline |
| `I` | Toggle side inspector panel |
| `F` | Reset dragged node positions and zoom |
| `/` | Focus search filter (models, PIDs, prompts) |
| `Esc` | Dismiss overlay, clear search, or clear selection |
| `?` | Toggle keyboard shortcut overlay |
| `Q` | Quit |

## License

MIT — see [LICENSE](LICENSE).
