"""Read the GGUF header and template fingerprint without importing a model runtime."""
import argparse
import hashlib
import json
from pathlib import Path
from struct import calcsize, unpack

FORMATS = {0: "B", 1: "b", 2: "H", 3: "h", 4: "I", 5: "i", 6: "f", 7: "?", 10: "Q", 11: "q", 12: "d"}


def header(file):
    def number(fmt):
        return unpack("<"+fmt, file.read(calcsize("<"+fmt)))[0]

    def value(kind, keep=False):
        if kind in FORMATS:
            return number(FORMATS[kind])
        if kind == 8:
            n = number("Q")
            if n > 16*1024*1024:
                raise ValueError("Malformed GGUF string")
            if keep:
                return file.read(n).decode("utf-8")
            file.seek(n, 1)
        elif kind == 9:
            child, n = number("I"), number("Q")
            if n > 10_000_000 or child == 9:
                raise ValueError("Unexpected metadata array")
            if child in FORMATS:
                file.seek(n * calcsize("<"+FORMATS[child]), 1)
            else:
                for _ in range(n):
                    value(child)
        else:
            raise ValueError("Unknown metadata field")

    if file.read(4) != b"GGUF" or number("I") != 3:
        raise ValueError("Expected GGUF v3")
    tensors, count = number("Q"), number("Q")
    result = {"tensors": tensors}
    for _ in range(count):
        name = value(8, True)
        keep = name in {"general.name", "general.architecture", "general.file_type",
                        "general.quantization_version", "qwen35.block_count", "tokenizer.chat_template"}
        data = value(number("I"), keep)
        if name == "tokenizer.chat_template":
            result.update(template_sha256=hashlib.sha256(data.encode()).hexdigest(),
                          enable_thinking="enable_thinking" in data, think_marker="<think>" in data)
        elif keep:
            result[name] = data
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", type=Path, nargs="+")
    parser.add_argument("--hash", action="store_true")
    opts = parser.parse_args()
    for path in opts.files:
        with path.open("rb") as f:
            info = header(f)
            info["bytes"] = path.stat().st_size
            if opts.hash:
                f.seek(0)
                info["sha256"] = hashlib.file_digest(f, "sha256").hexdigest()
            print(json.dumps(info, indent=2))
