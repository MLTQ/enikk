"""Zero-dependency Python telemetry client for Enikk.

Drop this into training scripts, multi-model pipelines, or custom agents to
report dynamic model load/unload intervals, training stages, and LLM/TTS/video
prompts & responses directly into Enikk's live graph and rolling timeline.

Never raises or blocks if Enikk isn't running.
"""

from __future__ import annotations

import contextlib
import json
import os
import socket
import time
from typing import Iterator, Optional


def default_socket_path() -> str:
    runtime = os.environ.get("XDG_RUNTIME_DIR")
    if runtime and os.path.isdir(runtime):
        return os.path.join(runtime, "enikk.sock")
    return f"/tmp/enikk-{os.getuid()}.sock"


class _CallRecorder:
    def __init__(self, client: "EnikkClient", payload: dict, start_monotonic: float):
        self._client = client
        self._payload = payload
        self._start = start_monotonic

    def set_response(
        self,
        response: str,
        *,
        thinking: str = "",
        status: int = 200,
        prompt_tokens: int = 0,
        completion_tokens: int = 0,
    ) -> None:
        self._payload["response"] = response
        if thinking:
            self._payload["thinking"] = thinking
        self._payload["status"] = status
        if prompt_tokens:
            self._payload["prompt_tokens"] = prompt_tokens
        if completion_tokens:
            self._payload["completion_tokens"] = completion_tokens

    def finish(self) -> None:
        self._payload["latency_ms"] = int((time.monotonic() - self._start) * 1000)
        self._payload["completed"] = True
        self._client._send(self._payload)


class EnikkClient:
    def __init__(self, socket_path: Optional[str] = None, pid: Optional[int] = None, timeout: float = 0.05):
        self.socket_path = socket_path or default_socket_path()
        self.pid = pid if pid is not None else os.getpid()
        self.timeout = timeout

    def _send(self, payload: dict) -> bool:
        payload.setdefault("pid", self.pid)
        payload.setdefault("timestamp_ms", int(time.time() * 1000))
        data = (json.dumps(payload, ensure_ascii=False) + "\n").encode("utf-8")
        try:
            with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
                s.settimeout(self.timeout)
                s.connect(self.socket_path)
                s.sendall(data)
            return True
        except OSError:
            return False

    def model_load(self, model: str, *, gpu: int = 0, vram_mb: float = 0.0, tag: str = "") -> bool:
        return self._send({
            "type": "model_load",
            "model": model,
            "gpu": gpu,
            "vram_mb": vram_mb,
            "tag": tag,
        })

    def model_unload(self, model: str, *, gpu: int = -1) -> bool:
        return self._send({
            "type": "model_unload",
            "model": model,
            "gpu": gpu,
        })

    @contextlib.contextmanager
    def loaded_model(self, model: str, *, gpu: int = 0, vram_mb: float = 0.0, tag: str = "") -> Iterator[None]:
        self.model_load(model, gpu=gpu, vram_mb=vram_mb, tag=tag)
        try:
            yield
        finally:
            self.model_unload(model, gpu=gpu)

    def stage(self, name: str, detail: str = "") -> bool:
        return self._send({
            "type": "stage",
            "stage": name,
            "detail": detail,
        })

    def exchange(
        self,
        *,
        target: str,
        prompt: str,
        response: str = "",
        thinking: str = "",
        system: str = "",
        model: str = "",
        dst_port: int = 0,
        latency_ms: int = 0,
        status: int = 200,
        path: str = "/v1/chat/completions",
        prompt_tokens: int = 0,
        completion_tokens: int = 0,
    ) -> bool:
        return self._send({
            "type": "exchange",
            "target": target,
            "dst_port": dst_port,
            "model": model,
            "system": system,
            "prompt": prompt,
            "thinking": thinking,
            "response": response,
            "latency_ms": latency_ms,
            "status": status,
            "path": path,
            "prompt_tokens": prompt_tokens,
            "completion_tokens": completion_tokens,
            "completed": True,
        })

    @contextlib.contextmanager
    def trace_call(
        self,
        *,
        target: str,
        prompt: str,
        model: str = "",
        dst_port: int = 0,
        system: str = "",
        path: str = "/v1/chat/completions",
    ) -> Iterator[_CallRecorder]:
        call_id = f"py-{self.pid}-{int(time.time() * 1000000)}"
        payload = {
            "type": "exchange",
            "id": call_id,
            "target": target,
            "dst_port": dst_port,
            "model": model,
            "system": system,
            "prompt": prompt,
            "response": "",
            "path": path,
            "status": 0,
            "completed": False,
        }
        self._send(payload)
        recorder = _CallRecorder(self, payload, time.monotonic())
        try:
            yield recorder
        finally:
            recorder.finish()
