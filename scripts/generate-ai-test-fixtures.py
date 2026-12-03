#!/usr/bin/env python3
"""Generate tiny (<1 KB each) deterministic synthetic ONNX test fixtures.

Pure Python 3 stdlib protobuf encoder targeting ONNX IR v8 / opset 17 so
JanusAiWorker.exe + onnxruntime.dll can execute real sessions and inference
across all 4 protocols without external Python package dependencies.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import struct
import sys

REPO_ROOT = Path(__file__).resolve().parents[1]
FIXTURES_DIR = REPO_ROOT / "tests" / "fixtures" / "ai"

ONNX_IR_VERSION = 8
ONNX_OPSET_VERSION = 17

TENSOR_FLOAT = 1
TENSOR_INT64 = 7

ATTR_INT = 2
ATTR_STRING = 3
ATTR_INTS = 7


def _varint(value: int) -> bytes:
    if value < 0:
        value &= (1 << 64) - 1
    out = bytearray()
    while value > 0x7F:
        out.append((value & 0x7F) | 0x80)
        value >>= 7
    out.append(value)
    return bytes(out)


def _field_varint(field_num: int, value: int) -> bytes:
    return _varint((field_num << 3) | 0) + _varint(value)


def _field_bytes(field_num: int, payload: bytes) -> bytes:
    return _varint((field_num << 3) | 2) + _varint(len(payload)) + payload


def _field_str(field_num: int, text: str) -> bytes:
    return _field_bytes(field_num, text.encode("utf-8"))


def _dimension(dim: int | str) -> bytes:
    if isinstance(dim, int):
        return _field_varint(1, dim)
    return _field_str(2, dim)


def _tensor_shape(dims: list[int | str]) -> bytes:
    return b"".join(_field_bytes(1, _dimension(d)) for d in dims)


def _value_info(name: str, elem_type: int, dims: list[int | str]) -> bytes:
    tensor_type = _field_varint(1, elem_type) + _field_bytes(2, _tensor_shape(dims))
    type_proto = _field_bytes(1, tensor_type)
    return _field_str(1, name) + _field_bytes(2, type_proto)


def _tensor_float(name: str, dims: list[int], values: list[float]) -> bytes:
    raw = struct.pack(f"<{len(values)}f", *values)
    return (
        b"".join(_field_varint(1, d) for d in dims)
        + _field_varint(2, TENSOR_FLOAT)
        + _field_str(8, name)
        + _field_bytes(9, raw)
    )


def _tensor_int64(name: str, dims: list[int], values: list[int]) -> bytes:
    raw = struct.pack(f"<{len(values)}q", *values)
    return (
        b"".join(_field_varint(1, d) for d in dims)
        + _field_varint(2, TENSOR_INT64)
        + _field_str(8, name)
        + _field_bytes(9, raw)
    )


def _attr_int(name: str, value: int) -> bytes:
    return _field_str(1, name) + _field_varint(3, value) + _field_varint(20, ATTR_INT)


def _attr_ints(name: str, values: list[int]) -> bytes:
    return (
        _field_str(1, name)
        + b"".join(_field_varint(8, v) for v in values)
        + _field_varint(20, ATTR_INTS)
    )


def _attr_str(name: str, value: str) -> bytes:
    return _field_str(1, name) + _field_str(4, value) + _field_varint(20, ATTR_STRING)


def _node(
    op_type: str,
    inputs: list[str],
    outputs: list[str],
    name: str,
    attributes: list[bytes] | None = None,
) -> bytes:
    parts = [
        *(_field_str(1, i) for i in inputs),
        *(_field_str(2, o) for o in outputs),
        _field_str(3, name),
        _field_str(4, op_type),
    ]
    if attributes:
        parts.extend(_field_bytes(5, a) for a in attributes)
    return b"".join(parts)


def _string_entry(key: str, value: str) -> bytes:
    return _field_str(1, key) + _field_str(2, value)


def _model(
    graph_name: str,
    nodes: list[bytes],
    inputs: list[bytes],
    outputs: list[bytes],
    initializers: list[bytes] | None = None,
    metadata: list[tuple[str, str]] | None = None,
) -> bytes:
    graph_parts = [
        *(_field_bytes(1, n) for n in nodes),
        _field_str(2, graph_name),
        *(_field_bytes(5, init) for init in (initializers or [])),
        *(_field_bytes(11, vi) for vi in inputs),
        *(_field_bytes(12, vo) for vo in outputs),
    ]
    opset = _field_str(1, "") + _field_varint(2, ONNX_OPSET_VERSION)
    model_parts = [
        _field_varint(1, ONNX_IR_VERSION),
        _field_str(2, "januspic"),
        _field_varint(5, 1),
        _field_bytes(7, b"".join(graph_parts)),
        _field_bytes(8, opset),
    ]
    if metadata:
        model_parts.extend(_field_bytes(14, _string_entry(k, v)) for k, v in metadata)
    return b"".join(model_parts)


def build_tiny_modnet() -> bytes:
    # Protocol 1 (modnet): [1,3,H,W] -> ReduceMean(axis=1) -> Sigmoid -> [1,1,H,W]
    return _model(
        graph_name="tiny_modnet",
        nodes=[
            _node(
                "ReduceMean",
                ["input"],
                ["mean"],
                "reduce",
                [_attr_ints("axes", [1]), _attr_int("keepdims", 1)],
            ),
            _node("Sigmoid", ["mean"], ["output"], "sigmoid"),
        ],
        inputs=[_value_info("input", TENSOR_FLOAT, [1, 3, "height", "width"])],
        outputs=[_value_info("output", TENSOR_FLOAT, [1, 1, "height", "width"])],
    )


def build_tiny_realesr_x4() -> bytes:
    # Protocol 2 (super-resolution): [1,3,H,W] -> Resize(scales=[1,1,4,4], nearest) -> [1,3,H*4,W*4]
    return _model(
        graph_name="tiny_realesr_x4",
        nodes=[
            _node(
                "Resize",
                ["input", "", "scales"],
                ["output"],
                "resize",
                [_attr_str("mode", "nearest")],
            )
        ],
        inputs=[_value_info("input", TENSOR_FLOAT, [1, 3, "height", "width"])],
        outputs=[_value_info("output", TENSOR_FLOAT, [1, 3, "out_h", "out_w"])],
        initializers=[_tensor_float("scales", [4], [1.0, 1.0, 4.0, 4.0])],
    )


def build_tiny_lama() -> bytes:
    # Protocol 3 (inpaint): (image*(1-mask) + mask*0.5)*255 -> [1,3,512,512]
    return _model(
        graph_name="tiny_lama",
        nodes=[
            _node("Sub", ["one", "mask"], ["inv_mask"], "sub"),
            _node("Mul", ["image", "inv_mask"], ["kept"], "mul_kept"),
            _node("Mul", ["mask", "fill"], ["filled"], "mul_fill"),
            _node("Add", ["kept", "filled"], ["blended"], "add"),
            _node("Mul", ["blended", "scale255"], ["output"], "mul_255"),
        ],
        inputs=[
            _value_info("image", TENSOR_FLOAT, [1, 3, 512, 512]),
            _value_info("mask", TENSOR_FLOAT, [1, 1, 512, 512]),
        ],
        outputs=[_value_info("output", TENSOR_FLOAT, [1, 3, 512, 512])],
        initializers=[
            _tensor_float("one", [1], [1.0]),
            _tensor_float("fill", [1], [0.5]),
            _tensor_float("scale255", [1], [255.0]),
        ],
    )


def build_tiny_ocr_det() -> bytes:
    # Protocol 4 (ocr det): [1,3,H,W] -> Sigmoid(Neg(ReduceMean(axis=1))) -> [1,1,H,W]
    # Dark text strokes have negative normalized values, yielding high probability (>0.8).
    return _model(
        graph_name="tiny_ocr_det",
        nodes=[
            _node(
                "ReduceMean",
                ["x"],
                ["mean"],
                "reduce",
                [_attr_ints("axes", [1]), _attr_int("keepdims", 1)],
            ),
            _node("Neg", ["mean"], ["neg"], "neg"),
            _node("Sigmoid", ["neg"], ["prob"], "sigmoid"),
        ],
        inputs=[_value_info("x", TENSOR_FLOAT, [1, 3, "height", "width"])],
        outputs=[_value_info("prob", TENSOR_FLOAT, [1, 1, "height", "width"])],
    )


def build_tiny_ocr_rec() -> bytes:
    # Protocol 4 (ocr rec): [1,3,48,W] -> [1,5,4] CTC logits decoding to "aba" (score 0.90)
    # metadata_props["character"] = "a\nb" -> charset: ["", "a", "b", " "]
    seq_len = 5
    num_classes = 4
    logits_bias = [-5.0] * (seq_len * num_classes)
    # t=0: 'a' (1) = 0.9; t=1: 'a' (1) = 0.8 (collapsed); t=2: blank (0) = 0.95;
    # t=3: 'b' (2) = 0.9; t=4: 'a' (1) = 0.9 -> avg(0.9, 0.9, 0.9) = 0.90
    peaks = [(0, 1, 0.9), (1, 1, 0.8), (2, 0, 0.95), (3, 2, 0.9), (4, 1, 0.9)]
    for t, cls_idx, val in peaks:
        logits_bias[t * num_classes + cls_idx] = val

    return _model(
        graph_name="tiny_ocr_rec",
        nodes=[
            _node(
                "ReduceMean",
                ["x"],
                ["reduced"],
                "reduce",
                [_attr_ints("axes", [1, 2]), _attr_int("keepdims", 0)],
            ),
            _node("Slice", ["reduced", "starts", "ends", "slice_axes"], ["sliced"], "slice"),
            _node("Unsqueeze", ["sliced", "unsq_axes"], ["unsq"], "unsqueeze"),
            _node("Mul", ["unsq", "zero"], ["zeroed"], "mul_zero"),
            _node("Add", ["zeroed", "logits_bias"], ["logits"], "add_bias"),
        ],
        inputs=[_value_info("x", TENSOR_FLOAT, [1, 3, 48, "width"])],
        outputs=[_value_info("logits", TENSOR_FLOAT, [1, seq_len, num_classes])],
        initializers=[
            _tensor_int64("starts", [1], [0]),
            _tensor_int64("ends", [1], [seq_len]),
            _tensor_int64("slice_axes", [1], [1]),
            _tensor_int64("unsq_axes", [1], [2]),
            _tensor_float("zero", [1], [0.0]),
            _tensor_float("logits_bias", [1, seq_len, num_classes], logits_bias),
        ],
        metadata=[("character", "a\nb")],
    )


FIXTURE_BUILDERS = {
    "tiny-modnet.onnx": build_tiny_modnet,
    "tiny-realesr-x4.onnx": build_tiny_realesr_x4,
    "tiny-lama.onnx": build_tiny_lama,
    "tiny-ocr-det.onnx": build_tiny_ocr_det,
    "tiny-ocr-rec.onnx": build_tiny_ocr_rec,
}


def generate_fixtures(output_dir: Path, check_only: bool) -> int:
    expected = {name: builder() for name, builder in FIXTURE_BUILDERS.items()}
    total_bytes = sum(len(data) for data in expected.values())
    if total_bytes >= 10 * 1024:
        print(f"ERROR: total fixture size {total_bytes} bytes exceeds 10 KB limit", file=sys.stderr)
        return 1
    for name, data in expected.items():
        if len(data) >= 1024:
            print(f"ERROR: fixture {name} is {len(data)} bytes (>= 1 KB limit)", file=sys.stderr)
            return 1

    if check_only:
        for name, data in expected.items():
            path = output_dir / name
            if not path.is_file():
                print(f"MISSING: {path}", file=sys.stderr)
                return 1
            actual = path.read_bytes()
            if actual != data:
                print(
                    f"DRIFT: {path} (expected {len(data)} bytes, found {len(actual)} bytes)",
                    file=sys.stderr,
                )
                return 1
        print(f"OK: {len(expected)} AI ONNX fixtures verified ({total_bytes} bytes total)")
        return 0

    output_dir.mkdir(parents=True, exist_ok=True)
    for name, data in expected.items():
        path = output_dir / name
        path.write_bytes(data)
        print(f"Wrote {path} ({len(data)} bytes)")
    print(f"Generated {len(expected)} AI ONNX fixtures ({total_bytes} bytes total)")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--check",
        action="store_true",
        help="Verify existing fixtures match deterministic generator output byte-for-byte.",
    )
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=FIXTURES_DIR,
        help="Target directory for generated .onnx fixtures.",
    )
    args = parser.parse_args(argv)
    return generate_fixtures(args.output_dir, args.check)


if __name__ == "__main__":
    raise SystemExit(main())
