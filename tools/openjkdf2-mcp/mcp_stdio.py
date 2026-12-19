"""Zero-dependency Python 3.11+ JSON-RPC 2.0 stdio transport for MCP."""
from __future__ import annotations

import json
import sys
import threading
import traceback
from typing import Any, Callable

SUPPORTED_PROTOCOL_VERSIONS = ("2025-03-26", "2024-11-05")
DEFAULT_PROTOCOL_VERSION = "2025-03-26"
MAX_MESSAGE_BYTES = 16 * 1024 * 1024

JSONRPC_PARSE_ERROR = -32700
JSONRPC_INVALID_REQUEST = -32600
JSONRPC_METHOD_NOT_FOUND = -32601
JSONRPC_INVALID_PARAMS = -32602
JSONRPC_INTERNAL_ERROR = -32603


class ToolExecutionError(RuntimeError):
    """Structured tool error surfaced to the MCP client via isError: true."""


class ToolSpec:
    """Registered MCP tool definition and handler."""

    def __init__(
        self,
        name: str,
        description: str,
        input_schema: dict[str, Any],
        handler: Callable[[dict[str, Any]], tuple[dict[str, Any], list[str]] | dict[str, Any]],
    ) -> None:
        self.name = name
        self.description = description
        self.input_schema = input_schema
        self.handler = handler

    def descriptor(self) -> dict[str, Any]:
        return {
            "name": self.name,
            "description": self.description,
            "inputSchema": self.input_schema,
        }


class StdioMCPServer:
    """Minimal, strict MCP JSON-RPC 2.0 server over binary stdio streams.

    Supports newline-delimited JSON-RPC (NDJSON, the default for MCP stdio) and
    transparently accepts Content-Length framed messages, replying in the same
    framing mode observed from the client.
    """

    def __init__(
        self,
        name: str,
        version: str,
        instructions: str = "",
        *,
        on_shutdown: Callable[[], None] | None = None,
    ) -> None:
        self.name = name
        self.version = version
        self.instructions = instructions
        self._on_shutdown = on_shutdown
        self._tools: dict[str, ToolSpec] = {}
        self._write_lock = threading.Lock()
        self._framing: str = "ndjson"
        self._initialized = False

    def register_tool(self, spec: ToolSpec) -> None:
        if spec.name in self._tools:
            raise ValueError(f"Duplicate tool name: {spec.name}")
        self._tools[spec.name] = spec

    def _read_message(self, in_stream: Any) -> tuple[dict[str, Any] | None, str | None, str | None]:
        """Read one JSON-RPC message.

        Returns (parsed_obj, error_message, detected_framing).
        Returns (None, None, None) on clean EOF.
        """
        while True:
            raw_line = in_stream.readline()
            if not raw_line:
                return None, None, None
            stripped = raw_line.strip()
            if not stripped:
                continue
            if stripped.startswith((b"{", b"[")):
                if len(raw_line) > MAX_MESSAGE_BYTES:
                    return None, "Message exceeds maximum allowed size", "ndjson"
                try:
                    decoded = raw_line.decode("utf-8")
                    obj = json.loads(decoded)
                except (UnicodeDecodeError, ValueError) as exc:
                    return None, f"Invalid JSON: {exc}", "ndjson"
                return obj, None, "ndjson"

            # Content-Length framing support (LSP / legacy MCP clients).
            headers: dict[str, str] = {}
            header_line = raw_line
            header_bytes = len(header_line)
            while True:
                if header_bytes > 16384:
                    return None, "Header section too large", "content-length"
                text = header_line.decode("ascii", errors="replace").strip()
                if not text:
                    break
                key, sep, value = text.partition(":")
                if not sep:
                    return None, f"Malformed header line: {text!r}", "ndjson"
                headers[key.strip().lower()] = value.strip()
                header_line = in_stream.readline()
                if not header_line:
                    return None, None, None
                header_bytes += len(header_line)

            length_raw = headers.get("content-length")
            if length_raw is None or not length_raw.isdigit():
                return None, "Missing or invalid Content-Length header", "content-length"
            length = int(length_raw)
            if length <= 0 or length > MAX_MESSAGE_BYTES:
                return None, f"Content-Length out of bounds: {length}", "content-length"
            body = bytearray()
            while len(body) < length:
                chunk = in_stream.read(length - len(body))
                if not chunk:
                    return None, None, None
                body.extend(chunk)
            try:
                obj = json.loads(bytes(body).decode("utf-8"))
            except (UnicodeDecodeError, ValueError) as exc:
                return None, f"Invalid JSON body: {exc}", "content-length"
            return obj, None, "content-length"

    def _write_message(self, out_stream: Any, payload: dict[str, Any], framing: str | None = None) -> None:
        encoded = json.dumps(
            payload,
            separators=(",", ":"),
            ensure_ascii=False,
            allow_nan=False,
        ).encode("utf-8")
        mode = framing or self._framing
        with self._write_lock:
            if mode == "content-length":
                header = f"Content-Length: {len(encoded)}\r\n\r\n".encode("ascii")
                out_stream.write(header)
                out_stream.write(encoded)
            else:
                out_stream.write(encoded)
                out_stream.write(b"\n")
            out_stream.flush()

    @staticmethod
    def _ok_response(req_id: Any, result: Any) -> dict[str, Any]:
        return {"jsonrpc": "2.0", "id": req_id, "result": result}

    @staticmethod
    def _error_response(req_id: Any, code: int, message: str, data: Any = None) -> dict[str, Any]:
        err: dict[str, Any] = {"code": code, "message": message}
        if data is not None:
            err["data"] = data
        return {"jsonrpc": "2.0", "id": req_id, "error": err}

    def handle_message(self, message: Any) -> dict[str, Any] | None:
        """Process one decoded JSON-RPC object. Returns response dict or None for notifications."""
        if not isinstance(message, dict):
            return self._error_response(None, JSONRPC_INVALID_REQUEST, "Request must be a JSON object")

        has_id = "id" in message
        req_id = message.get("id")
        if has_id and (isinstance(req_id, bool) or (req_id is not None and not isinstance(req_id, (str, int)))):
            return self._error_response(None, JSONRPC_INVALID_REQUEST, "Invalid request id")

        if message.get("jsonrpc") != "2.0":
            if not has_id:
                return None
            return self._error_response(req_id, JSONRPC_INVALID_REQUEST, "jsonrpc must be '2.0'")

        method = message.get("method")
        if not isinstance(method, str) or not method:
            if not has_id:
                return None
            return self._error_response(req_id, JSONRPC_INVALID_REQUEST, "Missing or invalid method")

        params = message.get("params")
        if params is None:
            params = {}
        elif not isinstance(params, dict):
            if not has_id:
                return None
            return self._error_response(req_id, JSONRPC_INVALID_PARAMS, "params must be an object")

        # Notifications (no id, or explicit notifications/* without id) never receive a response.
        if method == "notifications/initialized":
            self._initialized = True
            return None
        if method.startswith("notifications/"):
            return None
        if not has_id:
            return None

        if method == "initialize":
            client_version = params.get("protocolVersion")
            negotiated = (
                client_version
                if isinstance(client_version, str) and client_version in SUPPORTED_PROTOCOL_VERSIONS
                else DEFAULT_PROTOCOL_VERSION
            )
            result: dict[str, Any] = {
                "protocolVersion": negotiated,
                "capabilities": {
                    "tools": {"listChanged": False},
                },
                "serverInfo": {
                    "name": self.name,
                    "version": self.version,
                },
            }
            if self.instructions:
                result["instructions"] = self.instructions
            return self._ok_response(req_id, result)

        if method == "ping":
            return self._ok_response(req_id, {})

        if method == "tools/list":
            return self._ok_response(
                req_id,
                {"tools": [spec.descriptor() for spec in self._tools.values()]},
            )

        if method == "tools/call":
            return self._handle_tool_call(req_id, params)

        return self._error_response(req_id, JSONRPC_METHOD_NOT_FOUND, f"Method not found: {method}")

    def _handle_tool_call(self, req_id: Any, params: dict[str, Any]) -> dict[str, Any]:
        tool_name = params.get("name")
        if not isinstance(tool_name, str) or not tool_name:
            return self._error_response(req_id, JSONRPC_INVALID_PARAMS, "Missing tool name")
        spec = self._tools.get(tool_name)
        if spec is None:
            return self._error_response(req_id, JSONRPC_INVALID_PARAMS, f"Unknown tool: {tool_name}")

        arguments = params.get("arguments")
        if arguments is None:
            arguments = {}
        if not isinstance(arguments, dict):
            return self._error_response(req_id, JSONRPC_INVALID_PARAMS, "Tool arguments must be an object")

        try:
            raw_result = spec.handler(arguments)
            images: list[str] = []
            if isinstance(raw_result, tuple) and len(raw_result) == 2:
                payload, images = raw_result
            else:
                payload = raw_result
            if not isinstance(payload, dict):
                payload = {"result": payload}
            text = json.dumps(payload, indent=2, ensure_ascii=False, allow_nan=False)
            content: list[dict[str, Any]] = [{"type": "text", "text": text}]
            for b64_png in images:
                content.append({
                    "type": "image",
                    "data": b64_png,
                    "mimeType": "image/png",
                })
            result: dict[str, Any] = {
                "content": content,
                "isError": False,
                "structuredContent": payload,
            }
            return self._ok_response(req_id, result)
        except (ToolExecutionError, ValueError, OSError, RuntimeError) as exc:
            err_payload = {"ok": False, "error": str(exc), "errorType": type(exc).__name__}
            return self._ok_response(
                req_id,
                {
                    "content": [
                        {
                            "type": "text",
                            "text": json.dumps(err_payload, indent=2, ensure_ascii=False, allow_nan=False),
                        }
                    ],
                    "isError": True,
                    "structuredContent": err_payload,
                },
            )
        except Exception as exc:  # pragma: no cover - defensive fallback
            print(f"[openjkdf2-mcp] unexpected error in {tool_name}: {exc}", file=sys.stderr, flush=True)
            traceback.print_exc(file=sys.stderr)
            err_payload = {"ok": False, "error": f"Internal error: {exc}", "errorType": type(exc).__name__}
            return self._ok_response(
                req_id,
                {
                    "content": [
                        {
                            "type": "text",
                            "text": json.dumps(err_payload, indent=2, ensure_ascii=False, allow_nan=False),
                        }
                    ],
                    "isError": True,
                    "structuredContent": err_payload,
                },
            )

    def serve(self, in_stream: Any, out_stream: Any) -> None:
        """Run the blocking JSON-RPC read/dispatch/write loop until EOF."""
        try:
            while True:
                msg, err, framing = self._read_message(in_stream)
                if framing is not None:
                    self._framing = framing
                if err is not None:
                    self._write_message(
                        out_stream,
                        self._error_response(None, JSONRPC_PARSE_ERROR, err),
                        framing=self._framing,
                    )
                    continue
                if msg is None:
                    break
                response = self.handle_message(msg)
                if response is not None:
                    self._write_message(out_stream, response, framing=self._framing)
        finally:
            if self._on_shutdown is not None:
                try:
                    self._on_shutdown()
                except Exception as exc:
                    print(f"[openjkdf2-mcp] shutdown cleanup error: {exc}", file=sys.stderr, flush=True)
