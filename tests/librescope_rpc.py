"""Minimal LibreScope binary RPC client for tests and tools.

The wire layout comes from `librescope_acqd --rpc-schema`, generated from the
C++ WireFields, so this module holds no copy of the contracts. Values are
plain Python: structs are dicts, enums are their names when the schema lists
them, optionals are None, vectors are lists and float32/uint16 vectors are
decoded with the array module.
"""
import array
import json
import os
import socket
import struct
import subprocess
import sys

MAGIC = b"LSRP"
VERSION = 1
REQUEST, RESPONSE, EVENT, STREAM = range(4)
ERROR_FLAG = 1
HEADER = struct.Struct("<4sBBHIII")
SCALARS = {"u8": "B", "u16": "H", "u32": "I", "u64": "Q", "i8": "b", "i16": "h", "i32": "i", "i64": "q",
           "f32": "f", "f64": "d", "bool": "?"}
ARRAY_CODES = {"u8": "B", "u16": "H", "u32": "I", "f32": "f", "f64": "d"}


class RpcError(Exception):
    def __init__(self, code, message):
        super().__init__(message)
        self.code = code


def load_schema(executable):
    out = subprocess.run([executable, "--rpc-schema"], check=True, capture_output=True, timeout=10).stdout
    return json.loads(out)


def default(t):
    if isinstance(t, str):
        return "" if t == "string" else (False if t == "bool" else 0)
    if "enum" in t:
        return t["names"][0] if "names" in t else 0
    if "optional" in t:
        return None
    if "vector" in t:
        return []
    if "array" in t:
        return [default(t["array"]) for _ in range(t["size"])]
    if "default" in t:
        return decode(t, bytes.fromhex(t["default"]), 0)[0]
    return {name: default(ft) for name, ft in t["struct"]}


def encode(t, value, out):
    if isinstance(t, str):
        if t == "string":
            data = value.encode()
            out += struct.pack("<I", len(data)) + data
        else:
            out += struct.pack("<" + SCALARS[t], value)
    elif "enum" in t:
        if isinstance(value, str):
            value = t["names"].index(value)
        out += struct.pack("<" + SCALARS[t["enum"]], value)
    elif "optional" in t:
        out += struct.pack("<?", value is not None)
        if value is not None:
            encode(t["optional"], value, out)
    elif "vector" in t:
        out += struct.pack("<I", len(value))
        element = t["vector"]
        if isinstance(element, str) and element in ARRAY_CODES:
            data = array.array(ARRAY_CODES[element], value)
            if sys.byteorder != "little":
                data.byteswap()
            out += data.tobytes()
        else:
            for item in value:
                encode(element, item, out)
    elif "array" in t:
        for item in value:
            encode(t["array"], item, out)
    else:
        # Fields not given take the C++ default of the struct.
        defaults = default(t)
        for name, ft in t["struct"]:
            field = value.get(name, defaults[name]) if isinstance(value, dict) else defaults[name]
            if isinstance(field, dict) and isinstance(ft, dict):
                inner = ft.get("optional", ft)
                if "struct" in inner:
                    field = {**default(inner), **field}
            encode(ft, field, out)


def decode(t, data, offset):
    if isinstance(t, str):
        if t == "string":
            (n,) = struct.unpack_from("<I", data, offset)
            offset += 4
            return data[offset:offset + n].decode(), offset + n
        fmt = "<" + SCALARS[t]
        return struct.unpack_from(fmt, data, offset)[0], offset + struct.calcsize(fmt)
    if "enum" in t:
        value, offset = decode(t["enum"], data, offset)
        return (t["names"][value] if "names" in t else value), offset
    if "optional" in t:
        present, offset = decode("bool", data, offset)
        return decode(t["optional"], data, offset) if present else (None, offset)
    if "vector" in t:
        (n,) = struct.unpack_from("<I", data, offset)
        offset += 4
        element = t["vector"]
        if isinstance(element, str) and element in ARRAY_CODES:
            values = array.array(ARRAY_CODES[element])
            size = n * values.itemsize
            values.frombytes(bytes(data[offset:offset + size]))
            if sys.byteorder != "little":
                values.byteswap()
            return values, offset + size
        items = []
        for _ in range(n):
            item, offset = decode(element, data, offset)
            items.append(item)
        return items, offset
    if "array" in t:
        items = []
        for _ in range(t["size"]):
            item, offset = decode(t["array"], data, offset)
            items.append(item)
        return items, offset
    result = {}
    for name, ft in t["struct"]:
        result[name], offset = decode(ft, data, offset)
    return result, offset


RPC_ERROR = {"struct": [["code", "u32"], ["message", "string"]]}


def connect_stream(directory, name, timeout=4):
    if os.name == "nt":
        return open(r"\\.\pipe\librescope-v1-" + name, "r+b", buffering=0)
    connection = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    connection.settimeout(timeout)
    connection.connect(str(directory / "librescope-v1" / name))
    return connection.makefile("rwb", buffering=0)


class Client:
    def __init__(self, schema, stream):
        self.contracts = schema["contracts"]
        self.stream = stream
        self.next_id = 1
        self.events = []

    def close(self):
        self.stream.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def frame(self, method, fields=None):
        """Encodes one request; returns (request_id, bytes)."""
        contract = self.contracts[method]
        payload = bytearray()
        encode(contract["request"], fields or {}, payload)
        request_id = self.next_id
        self.next_id += 1
        return request_id, HEADER.pack(MAGIC, VERSION, REQUEST, 0, contract["id"], request_id, len(payload)) + payload

    def write(self, data):
        self.stream.write(data)
        if hasattr(self.stream, "flush"):
            self.stream.flush()

    def send(self, method, fields=None):
        request_id, data = self.frame(method, fields)
        self.write(data)
        return request_id

    def _read_exact(self, n):
        data = bytearray()
        while len(data) < n:
            chunk = self.stream.read(n - len(data))
            if not chunk:
                raise ConnectionError("service closed the connection")
            data += chunk
        return bytes(data)

    def read_frame(self):
        magic, version, kind, flags, ident, request_id, size = HEADER.unpack(self._read_exact(HEADER.size))
        if magic != MAGIC or version != VERSION:
            raise ConnectionError("invalid frame")
        return kind, flags, ident, request_id, self._read_exact(size)

    def receive(self, method, request_id):
        contract = self.contracts[method]
        while True:
            kind, flags, ident, rid, payload = self.read_frame()
            if kind == EVENT:
                self.events.append((ident, payload))
                continue
            if kind != RESPONSE or rid != request_id or ident != contract["id"]:
                raise ConnectionError("unexpected response")
            if flags & ERROR_FLAG:
                error, _ = decode(RPC_ERROR, payload, 0)
                raise RpcError(error["code"], error["message"])
            value, end = decode(contract["response"], payload, 0)
            if end != len(payload):
                raise ConnectionError("trailing bytes in response")
            return value

    def call(self, method, fields=None):
        return self.receive(method, self.send(method, fields))

    def try_call(self, method, fields=None):
        try:
            return self.call(method, fields)
        except RpcError:
            return None
