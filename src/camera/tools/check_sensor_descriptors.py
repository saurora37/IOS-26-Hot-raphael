#!/usr/bin/env python3
"""Validate raphael camera sensor descriptors against schema.json (stdlib only).

Usage:
    python tools/check_sensor_descriptors.py [config/sensors]
"""
from __future__ import annotations

import json
import re
import sys
from pathlib import Path


class ValidationError(Exception):
    pass


def _type_ok(value, expected):
    if expected == "object":
        return isinstance(value, dict)
    if expected == "array":
        return isinstance(value, list)
    if expected == "string":
        return isinstance(value, str)
    if expected == "boolean":
        return isinstance(value, bool)
    if expected == "integer":
        return isinstance(value, int) and not isinstance(value, bool)
    if expected == "number":
        return isinstance(value, (int, float)) and not isinstance(value, bool)
    if expected == "null":
        return value is None
    raise ValidationError(f"unsupported schema type {expected!r}")


def validate(value, schema, path="$"):
    if "const" in schema and value != schema["const"]:
        raise ValidationError(f"{path}: expected const {schema['const']!r}, got {value!r}")

    if "enum" in schema and value not in schema["enum"]:
        raise ValidationError(f"{path}: {value!r} not in {schema['enum']!r}")

    if "type" in schema:
        types = schema["type"]
        if isinstance(types, str):
            types = [types]
        if not any(_type_ok(value, t) for t in types):
            raise ValidationError(f"{path}: expected type {types}, got {type(value).__name__}")

    if isinstance(value, str):
        if "minLength" in schema and len(value) < schema["minLength"]:
            raise ValidationError(f"{path}: string shorter than {schema['minLength']}")
        if "pattern" in schema and not re.search(schema["pattern"], value):
            raise ValidationError(f"{path}: {value!r} does not match {schema['pattern']!r}")

    if isinstance(value, (int, float)) and not isinstance(value, bool):
        if "minimum" in schema and value < schema["minimum"]:
            raise ValidationError(f"{path}: {value} < minimum {schema['minimum']}")
        if "maximum" in schema and value > schema["maximum"]:
            raise ValidationError(f"{path}: {value} > maximum {schema['maximum']}")
        if "exclusiveMinimum" in schema and value <= schema["exclusiveMinimum"]:
            raise ValidationError(f"{path}: {value} <= exclusiveMinimum {schema['exclusiveMinimum']}")

    if isinstance(value, dict):
        props = schema.get("properties", {})
        for name in schema.get("required", []):
            if name not in value:
                raise ValidationError(f"{path}: missing required property {name!r}")
        if schema.get("additionalProperties") is False:
            extra = sorted(set(value) - set(props))
            if extra:
                raise ValidationError(f"{path}: unexpected properties {extra}")
        for name, child in value.items():
            if name in props:
                validate(child, props[name], f"{path}.{name}")

    if isinstance(value, list):
        if "minItems" in schema and len(value) < schema["minItems"]:
            raise ValidationError(f"{path}: fewer than {schema['minItems']} items")
        if "maxItems" in schema and len(value) > schema["maxItems"]:
            raise ValidationError(f"{path}: more than {schema['maxItems']} items")
        if schema.get("uniqueItems") and len({json.dumps(v, sort_keys=True) for v in value}) != len(value):
            raise ValidationError(f"{path}: items are not unique")
        if "items" in schema:
            for i, item in enumerate(value):
                validate(item, schema["items"], f"{path}[{i}]")


def validate_directory(directory: Path) -> int:
    schema_path = directory / "schema.json"
    if not schema_path.is_file():
        raise ValidationError(f"missing {schema_path}")
    schema = json.loads(schema_path.read_text(encoding="utf-8"))

    seen_ids = {}
    seen_names = {}
    checked = 0
    for path in sorted(directory.glob("*.json")):
        if path.name == "schema.json":
            continue
        doc = json.loads(path.read_text(encoding="utf-8"))
        validate(doc, schema)
        name = doc["name"]
        sensor_id = doc["id"]
        if name in seen_names:
            raise ValidationError(f"{path}: duplicate name {name!r} (also {seen_names[name]})")
        if sensor_id in seen_ids:
            raise ValidationError(f"{path}: duplicate id {sensor_id} (also {seen_ids[sensor_id]})")
        seen_names[name] = path.name
        seen_ids[sensor_id] = path.name
        checked += 1
        print(f"OK {path.name}: {name} id={sensor_id} position={doc['position']} modes={len(doc['modes'])}")
    if checked == 0:
        raise ValidationError(f"no sensor descriptors in {directory}")
    return checked


def main() -> int:
    root = Path(__file__).resolve().parent.parent
    directory = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else root / "config" / "sensors"
    try:
        checked = validate_directory(directory)
    except ValidationError as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        return 1
    print(f"validated {checked} sensor descriptor(s)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())