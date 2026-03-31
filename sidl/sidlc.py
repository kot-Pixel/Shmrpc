#!/usr/bin/env python3
"""
sidlc: Minimal SIDL -> C++ Stub/Proxy generator for ShmRpc.

Design goals:
- AIDL-like surface syntax.
- FlatBuffers-friendly method types (alias.Type syntax).
- Generates C++ only (MVP).

Methods:
- Legacy (single `in`, unary return / oneway): request root = param type, response = return type.
- Aggregate: multiple params and/or `out` / `inout`. User defines in imported .fbs:
    table <InterfaceName>_<MethodName>_Request  { ... }  // fields: each `in` and `inout` in SIDL order
    table <InterfaceName>_<MethodName>_Response { ... } // fields: optional `result` (if return not void),
                                                          // then each `out` and `inout` in SIDL order
"""

import argparse
import dataclasses
import pathlib
import re
import sys
from typing import Dict, List, Optional, Tuple


@dataclasses.dataclass
class ImportFbs:
    path: str
    alias: str

    @property
    def generated_header(self) -> str:
        p = pathlib.Path(self.path)
        return f"{p.stem}_generated.h"


@dataclasses.dataclass
class Param:
    direction: str
    type_name: str
    name: str


@dataclasses.dataclass
class Method:
    oneway: bool
    return_type: str
    name: str
    params: List[Param]


@dataclasses.dataclass
class Interface:
    name: str
    methods: List[Method]


@dataclasses.dataclass
class SidlFile:
    package: str
    imports: List[ImportFbs]
    channel: str
    interface: Interface


PACKAGE_RE = re.compile(r"^\s*package\s+([A-Za-z_]\w*(?:\.[A-Za-z_]\w*)*)\s*;\s*$")
IMPORT_RE = re.compile(r'^\s*import_fbs\s+"([^"]+)"\s+as\s+([A-Za-z_]\w*)\s*;\s*$')
CHANNEL_RE = re.compile(r'^\s*channel\s+"([^"]*)"\s*;\s*$')
INTERFACE_RE = re.compile(r"^\s*interface\s+([A-Za-z_]\w*)\s*\{\s*$")
METHOD_RE = re.compile(
    r"^\s*(oneway\s+)?([A-Za-z_]\w*(?:\.[A-Za-z_]\w*)?|void)\s+([A-Za-z_]\w*)\s*\((.*)\)\s*;\s*$"
)
# inout before in, so "inout" is not parsed as "in" + "out..."
PARAM_RE = re.compile(
    r"^\s*(inout|out|in)?\s*([A-Za-z_]\w*(?:\.[A-Za-z_]\w*)?)\s+([A-Za-z_]\w*)\s*$"
)


def parse_params(raw: str) -> List[Param]:
    raw = raw.strip()
    if not raw:
        return []
    out: List[Param] = []
    for part in raw.split(","):
        m = PARAM_RE.match(part.strip())
        if not m:
            raise ValueError(f"Invalid parameter syntax: {part!r}")
        direction = m.group(1) or "in"
        out.append(Param(direction=direction, type_name=m.group(2), name=m.group(3)))
    return out


def parse_sidl(text: str) -> SidlFile:
    lines = text.splitlines()

    package = ""
    imports: List[ImportFbs] = []
    channel: Optional[str] = None
    iface: Optional[Interface] = None
    in_interface = False
    methods: List[Method] = []

    for i, raw in enumerate(lines, start=1):
        line = raw.strip()
        if not line or line.startswith("//"):
            continue

        if not in_interface:
            m = PACKAGE_RE.match(line)
            if m:
                package = m.group(1)
                continue
            m = IMPORT_RE.match(line)
            if m:
                imports.append(ImportFbs(path=m.group(1), alias=m.group(2)))
                continue
            m = CHANNEL_RE.match(line)
            if m:
                if channel is not None:
                    raise ValueError(f"Line {i}: duplicate channel declaration")
                channel = m.group(1)
                if not channel:
                    raise ValueError(f"Line {i}: channel string must not be empty")
                continue
            m = INTERFACE_RE.match(line)
            if m:
                iface = Interface(name=m.group(1), methods=[])
                in_interface = True
                continue
            raise ValueError(f"Line {i}: unexpected content: {line!r}")

        if line == "}":
            in_interface = False
            continue

        m = METHOD_RE.match(line)
        if not m:
            raise ValueError(f"Line {i}: invalid method declaration: {line!r}")

        oneway = bool(m.group(1))
        ret_type = m.group(2)
        name = m.group(3)
        params = parse_params(m.group(4))
        methods.append(Method(oneway=oneway, return_type=ret_type, name=name, params=params))

    if not package:
        raise ValueError("Missing package declaration")
    if iface is None:
        raise ValueError("Missing interface declaration")
    if in_interface:
        raise ValueError("Interface block not closed")
    iface.methods = methods

    if channel is None:
        channel = f"shmrpc.{package}"

    validate_basic(iface)
    return SidlFile(package=package, imports=imports, channel=channel, interface=iface)


def extract_alias(sidl_type: str) -> str:
    parts = sidl_type.split(".")
    return parts[0] if len(parts) >= 2 else ""


def fbs_table_stem(sidl_type: str) -> str:
    parts = sidl_type.split(".")
    return parts[-1] if parts else sidl_type


def is_legacy_method(m: Method) -> bool:
    """Single `in` only: unary uses param type as request root; oneway uses param type."""
    if len(m.params) != 1 or m.params[0].direction != "in":
        return False
    if m.oneway:
        return m.return_type == "void"
    return m.return_type != "void"


def aggregate_request_table_name(iface_name: str, method_name: str) -> str:
    return f"{iface_name}_{method_name}_Request"


def aggregate_response_table_name(iface_name: str, method_name: str) -> str:
    return f"{iface_name}_{method_name}_Response"


def validate_basic(iface: Interface) -> None:
    for m in iface.methods:
        if not m.params:
            raise ValueError(f"Method {m.name}: at least one parameter is required")
        if m.oneway:
            if m.return_type != "void":
                raise ValueError(f"Method {m.name}: oneway must return void")
            for p in m.params:
                if p.direction not in ("in",):
                    raise ValueError(f"Method {m.name}: oneway allows only `in` parameters")
        else:
            has_out = any(p.direction in ("out", "inout") for p in m.params)
            if m.return_type == "void" and not has_out:
                raise ValueError(
                    f"Method {m.name}: non-oneway void return requires at least one `out` or `inout` parameter"
                )
            if m.return_type != "void" and "." not in m.return_type:
                raise ValueError(f"Method {m.name}: return type must be alias.Type or void")
        for p in m.params:
            if "." not in p.type_name:
                raise ValueError(f"Method {m.name}: param type must be alias.Type")


def _table_fields_match(
    tables: Dict[str, List[Tuple[str, str]]], tname: str, expected: List[Tuple[str, str]], ctx: str
) -> None:
    if tname not in tables:
        raise ValueError(
            f"{ctx}: missing FlatBuffers table {tname!r}. "
            f"Define it in an imported .fbs (see sidl/README.md for aggregate naming)."
        )
    actual = tables[tname]
    if len(actual) != len(expected):
        raise ValueError(
            f"{ctx}: table {tname!r} has {len(actual)} fields, expected {len(expected)} {expected!r}"
        )
    for i, ((an, at), (en, et)) in enumerate(zip(actual, expected)):
        if an != en or at != et:
            raise ValueError(
                f"{ctx}: table {tname!r} field {i}: got ({an!r}, {at!r}), expected ({en!r}, {et!r})"
            )


def expected_request_fields(m: Method) -> List[Tuple[str, str]]:
    out: List[Tuple[str, str]] = []
    for p in m.params:
        if p.direction in ("in", "inout"):
            out.append((p.name, fbs_table_stem(p.type_name)))
    return out


def expected_response_fields(m: Method) -> List[Tuple[str, str]]:
    out: List[Tuple[str, str]] = []
    if not m.oneway and m.return_type != "void":
        out.append(("result", fbs_table_stem(m.return_type)))
    for p in m.params:
        if p.direction in ("out", "inout"):
            out.append((p.name, fbs_table_stem(p.type_name)))
    return out


def validate_fbs_for_spec(spec: SidlFile, tables: Dict[str, List[Tuple[str, str]]]) -> None:
    iface = spec.interface
    for m in iface.methods:
        if is_legacy_method(m):
            continue
        aliases = {extract_alias(p.type_name) for p in m.params}
        if m.return_type != "void":
            aliases.add(extract_alias(m.return_type))
        aliases.discard("")
        if len(aliases) != 1:
            raise ValueError(
                f"Method {m.name}: aggregate methods require all types in the same import alias namespace; "
                f"got {sorted(aliases)}"
            )
        alias = next(iter(aliases))
        req_name = aggregate_request_table_name(iface.name, m.name)
        exp_req = expected_request_fields(m)
        _table_fields_match(tables, req_name, exp_req, f"Method {m.name} request")

        if m.oneway:
            return

        resp_name = aggregate_response_table_name(iface.name, m.name)
        exp_resp = expected_response_fields(m)
        _table_fields_match(tables, resp_name, exp_resp, f"Method {m.name} response")


def cpp_type(sidl_type: str) -> str:
    return "::" + sidl_type.replace(".", "::")


def ns_open(package: str) -> str:
    chunks = package.split(".")
    return "\n".join(f"namespace {c} {{" for c in chunks)


def ns_close(package: str) -> str:
    chunks = package.split(".")
    return "\n".join(f"}}  // namespace {c}" for c in reversed(chunks))


# --- FlatBuffers .fbs table parsing (for typed client helpers) ---------------------------------

TABLE_RE = re.compile(r"table\s+(\w+)\s*\{([^}]*)\}", re.MULTILINE | re.DOTALL)


def _strip_fbs_comments(text: str) -> str:
    out = []
    for line in text.splitlines():
        if "//" in line:
            line = line.split("//", 1)[0]
        out.append(line)
    return "\n".join(out)


def load_fbs_tables(sidl_path: pathlib.Path, imports: List[ImportFbs]) -> Dict[str, List[Tuple[str, str]]]:
    """Map table name -> [(field_name, fbs_type), ...] in declaration order."""
    tables: Dict[str, List[Tuple[str, str]]] = {}
    for imp in imports:
        p = sidl_path.parent / imp.path
        if not p.is_file():
            continue
        raw = _strip_fbs_comments(p.read_text(encoding="utf-8"))
        for m in TABLE_RE.finditer(raw):
            tname, body = m.group(1), m.group(2)
            fields: List[Tuple[str, str]] = []
            for line in body.splitlines():
                line = line.strip()
                if not line:
                    continue
                fm = re.match(r"^(\w+)\s*:\s*(\w+)\s*;\s*$", line)
                if fm:
                    fields.append((fm.group(1), fm.group(2)))
            tables[tname] = fields
    return tables


def fbs_type_to_cpp_param(fbs_t: str) -> Optional[str]:
    m = {
        "bool": "bool",
        "byte": "int8_t",
        "ubyte": "uint8_t",
        "short": "int16_t",
        "ushort": "uint16_t",
        "int": "int32_t",
        "uint": "uint32_t",
        "float": "float",
        "double": "double",
        "long": "int64_t",
        "ulong": "uint64_t",
        "string": "const std::string&",
    }
    return m.get(fbs_t)


def fbs_type_to_cpp_out_param(fbs_t: str) -> Optional[str]:
    """Pointer target type for decoding FlatBuffers response fields."""
    m = {
        "bool": "bool",
        "byte": "int8_t",
        "ubyte": "uint8_t",
        "short": "int16_t",
        "ushort": "uint16_t",
        "int": "int32_t",
        "uint": "uint32_t",
        "float": "float",
        "double": "double",
        "long": "int64_t",
        "ulong": "uint64_t",
        "string": "std::string",
    }
    return m.get(fbs_t)


def sidl_alias_and_table(sidl_type: str) -> Tuple[str, str]:
    parts = sidl_type.split(".")
    if len(parts) < 2:
        return "", ""
    return parts[0], parts[-1]


def emit_typed_proxy_methods(
    m: Method,
    tables: Dict[str, List[Tuple[str, str]]],
) -> Optional[List[str]]:
    """If the request/response tables use only scalar/string fields, emit friendly overloads."""
    if not is_legacy_method(m):
        return None
    _, req_table = sidl_alias_and_table(m.params[0].type_name)
    if not req_table or req_table not in tables:
        return None
    req_fields = tables[req_table]
    for _, ft in req_fields:
        if fbs_type_to_cpp_param(ft) is None:
            return None

    req_cpp_ns = cpp_type(m.params[0].type_name).rsplit("::", 1)[0]
    # flatc emits Create*Direct only for tables that need it (e.g. string fields); scalar-only tables use Create* only.
    has_string_field = any(ft == "string" for _, ft in req_fields)
    create_req = f"Create{req_table}Direct" if has_string_field else f"Create{req_table}"

    lines: List[str] = []

    if m.oneway:
        plist = []
        call_args = ["fbb"]
        for fname, ft in req_fields:
            cpp_t = fbs_type_to_cpp_param(ft)
            assert cpp_t
            plist.append(f"{cpp_t} {fname}")
            if ft == "string":
                call_args.append(f"{fname}.c_str()")
            else:
                call_args.append(fname)
        lines.append(f"    bool {m.name}({', '.join(plist)}) {{")
        lines.append("        flatbuffers::FlatBufferBuilder fbb;")
        lines.append(f"        const auto req_off = {req_cpp_ns}::{create_req}({', '.join(call_args)});")
        lines.append("        fbb.Finish(req_off);")
        lines.append(f"        return {m.name}Buffer(fbb.GetBufferPointer(), fbb.GetSize());")
        lines.append("    }")
        lines.append("")
        return lines

    _, resp_table = sidl_alias_and_table(m.return_type)
    if not resp_table or resp_table not in tables:
        return None
    resp_fields = tables[resp_table]
    for _, ft in resp_fields:
        if fbs_type_to_cpp_out_param(ft) is None:
            return None

    resp_cpp_type = cpp_type(m.return_type)

    plist = []
    call_args = ["fbb"]
    for fname, ft in req_fields:
        cpp_t = fbs_type_to_cpp_param(ft)
        assert cpp_t
        plist.append(f"{cpp_t} {fname}")
        if ft == "string":
            call_args.append(f"{fname}.c_str()")
        else:
            call_args.append(fname)

    out_params: List[str] = []
    unpack: List[str] = []
    for fname, ft in resp_fields:
        out_t = fbs_type_to_cpp_out_param(ft)
        if out_t is None:
            return None
        out_params.append(f"{out_t}* out_{fname} = nullptr")
        if ft == "string":
            unpack.append(f"        if (out_{fname}) {{")
            unpack.append(
                f"            *out_{fname} = response->{fname}() ? response->{fname}()->str() : \"\";"
            )
            unpack.append("        }")
        else:
            unpack.append(f"        if (out_{fname}) {{")
            unpack.append(f"            *out_{fname} = response->{fname}();")
            unpack.append("        }")

    lines.append(f"    bool {m.name}({', '.join(plist + out_params)}) {{")
    lines.append("        flatbuffers::FlatBufferBuilder fbb;")
    lines.append(f"        const auto req_off = {req_cpp_ns}::{create_req}({', '.join(call_args)});")
    lines.append("        fbb.Finish(req_off);")
    lines.append("        std::vector<uint8_t> response_bytes;")
    lines.append(f"        const {resp_cpp_type}* response = nullptr;")
    lines.append(
        f"        if (!{m.name}Buffer(fbb.GetBufferPointer(), fbb.GetSize(), response_bytes, response) || response == nullptr) {{"
    )
    lines.append("            return false;")
    lines.append("        }")
    for u in unpack:
        lines.append(u)
    lines.append("        return true;")
    lines.append("    }")
    lines.append("")
    return lines


def emit_notify_oneway_to_session(
    iface: Interface,
    m: Method,
    tables: Dict[str, List[Tuple[str, str]]],
) -> Optional[List[str]]:
    """Server -> client session: notify_remote with typed args (same shape as typed *Proxy oneway)."""
    if not is_legacy_method(m) or not m.oneway:
        return None
    _, req_table = sidl_alias_and_table(m.params[0].type_name)
    if not req_table or req_table not in tables:
        return None
    req_fields = tables[req_table]
    for _, ft in req_fields:
        if fbs_type_to_cpp_param(ft) is None:
            return None
    req_cpp_ns = cpp_type(m.params[0].type_name).rsplit("::", 1)[0]
    has_string_field = any(ft == "string" for _, ft in req_fields)
    create_req = f"Create{req_table}Direct" if has_string_field else f"Create{req_table}"
    plist: List[str] = []
    call_args: List[str] = ["fbb"]
    for fname, ft in req_fields:
        cpp_t = fbs_type_to_cpp_param(ft)
        assert cpp_t
        plist.append(f"{cpp_t} {fname}")
        if ft == "string":
            call_args.append(f"{fname}.c_str()")
        else:
            call_args.append(fname)
    rpc_method = f'"{iface.name}.{m.name}"'
    fn = f"notify_{iface.name}_{m.name}"
    lines: List[str] = []
    lines.append("// Server -> client session: typed notify (no manual FlatBuffers / method string).")
    lines.append(f"inline bool {fn}(ShmRpcService& svc, shmipc_session_t* sess, {', '.join(plist)}) {{")
    lines.append("    flatbuffers::FlatBufferBuilder fbb;")
    lines.append(f"    const auto req_off = {req_cpp_ns}::{create_req}({', '.join(call_args)});")
    lines.append("    fbb.Finish(req_off);")
    lines.append(f"    return svc.notify_remote(sess, {rpc_method}, fbb.GetBufferPointer(), fbb.GetSize());")
    lines.append("}")
    lines.append("")
    return lines


def _iface_method_req_cpp(iface: Interface, m: Method) -> str:
    alias = extract_alias(m.params[0].type_name)
    t = aggregate_request_table_name(iface.name, m.name)
    return cpp_type(f"{alias}.{t}")


def _iface_method_resp_cpp(iface: Interface, m: Method) -> str:
    alias = extract_alias(m.params[0].type_name)
    t = aggregate_response_table_name(iface.name, m.name)
    return cpp_type(f"{alias}.{t}")


def generate_hpp(spec: SidlFile, source_name: str, sidl_path: pathlib.Path) -> str:
    iface = spec.interface
    emit_single_oneway_extras = len(iface.methods) == 1 and iface.methods[0].oneway
    fbs_tables = load_fbs_tables(sidl_path, spec.imports)
    guard = f"SIDL_GEN_{spec.package.replace('.', '_').upper()}_{iface.name.upper()}_HPP"
    lines: List[str] = []

    lines.append(f"#ifndef {guard}")
    lines.append(f"#define {guard}")
    lines.append("")
    lines.append("// Generated by sidlc.py. Do not edit manually.")
    lines.append(f"// Source: {source_name}")
    lines.append("")
    lines.append("#include <cstddef>")
    lines.append("#include <cstdint>")
    lines.append("#include <memory>")
    lines.append("#include <stdexcept>")
    lines.append("#include <string>")
    lines.append("#include <vector>")
    if emit_single_oneway_extras:
        lines.append("#include <functional>")
    lines.append("")
    lines.append('#include "ShmRpcProxy.hpp"')
    lines.append('#include "ShmRpcService.hpp"')
    lines.append("")
    lines.append('#include "flatbuffers/flatbuffers.h"')
    lines.append('#include "flatbuffers/verifier.h"')
    for imp in spec.imports:
        lines.append(f'#include "{imp.generated_header}"')
    lines.append("")
    lines.append(ns_open(spec.package))
    lines.append("")
    ch = spec.channel.replace("\\", "\\\\").replace('"', '\\"')
    lines.append(f'inline constexpr const char* kChannelName = "{ch}";')
    lines.append("")
    lines.append(f"class {iface.name} {{")
    lines.append("public:")
    lines.append(f"    virtual ~{iface.name}() = default;")
    for m in iface.methods:
        if is_legacy_method(m):
            req_sig = f"const {cpp_type(m.params[0].type_name)}& req"
            if m.oneway:
                lines.append(f"    virtual void {m.name}({req_sig}) = 0;")
            else:
                lines.append(
                    f"    virtual flatbuffers::Offset<{cpp_type(m.return_type)}> {m.name}({req_sig}, flatbuffers::FlatBufferBuilder& fbb) = 0;"
                )
        else:
            req_t = _iface_method_req_cpp(iface, m)
            req_sig = f"const {req_t}& req"
            if m.oneway:
                lines.append(f"    virtual void {m.name}({req_sig}) = 0;")
            else:
                resp_t = _iface_method_resp_cpp(iface, m)
                lines.append(
                    f"    virtual flatbuffers::Offset<{resp_t}> {m.name}({req_sig}, flatbuffers::FlatBufferBuilder& fbb) = 0;"
                )
    lines.append("};")
    lines.append("")

    # Stub: register handlers on ShmRpcService (normal server).
    # ClientStub: same dispatch table on ShmRpcProxy — use when this process *receives* calls on the
    # proxy (e.g. server-initiated callbacks). See examples/callback_smoke_main.cpp.
    stub_name = f"{iface.name}Stub"
    stub_variants: List[Tuple[str, str, str, str]] = [
        (f"{iface.name}Stub", "ShmRpcService& service", "service_", "service"),
        (f"{iface.name}ClientStub", "ShmRpcProxy& rpc", "rpc_", "rpc"),
    ]
    for class_name, ctor_params, member_prefix, transport_param in stub_variants:
        lines.append(f"class {class_name} {{")
        lines.append("public:")
        lines.append(
            f"    {class_name}({ctor_params}, {iface.name}& impl) : {member_prefix}({transport_param}), impl_(impl) {{"
        )
        for m in iface.methods:
            rpc_method = f'"{iface.name}.{m.name}"'
            if is_legacy_method(m):
                if m.oneway:
                    req_t = cpp_type(m.params[0].type_name)
                    lines.append(
                        f"        {member_prefix}.register_oneway_method<{req_t}>({rpc_method}, [this](const {req_t}* req) {{"
                    )
                    lines.append(f"            impl_.{m.name}(*req);")
                    lines.append("        });")
                else:
                    req_t = cpp_type(m.params[0].type_name)
                    resp_t = cpp_type(m.return_type)
                    lines.append(
                        f"        {member_prefix}.register_method<{req_t}, {resp_t}>({rpc_method}, [this](const {req_t}* req, flatbuffers::FlatBufferBuilder& fbb) {{"
                    )
                    lines.append(f"            return impl_.{m.name}(*req, fbb);")
                    lines.append("        });")
            else:
                req_t = _iface_method_req_cpp(iface, m)
                if m.oneway:
                    lines.append(
                        f"        {member_prefix}.register_oneway_method<{req_t}>({rpc_method}, [this](const {req_t}* req) {{"
                    )
                    lines.append(f"            impl_.{m.name}(*req);")
                    lines.append("        });")
                else:
                    resp_t = _iface_method_resp_cpp(iface, m)
                    lines.append(
                        f"        {member_prefix}.register_method<{req_t}, {resp_t}>({rpc_method}, [this](const {req_t}* req, flatbuffers::FlatBufferBuilder& fbb) {{"
                    )
                    lines.append(f"            return impl_.{m.name}(*req, fbb);")
                    lines.append("        });")
        lines.append("    }")
        lines.append("")
        lines.append("private:")
        if member_prefix == "service_":
            lines.append("    ShmRpcService& service_;")
        else:
            lines.append("    ShmRpcProxy& rpc_;")
        lines.append(f"    {iface.name}& impl_;")
        lines.append("};")
        lines.append("")

    if emit_single_oneway_extras:
        m0 = iface.methods[0]
        rpc_method = f'"{iface.name}.{m0.name}"'
        if is_legacy_method(m0):
            req_t_oneway = cpp_type(m0.params[0].type_name)
        else:
            req_t_oneway = _iface_method_req_cpp(iface, m0)
        lines.append("// Client: register handler with std::function (no *ClientStub / ICallback impl).")
        lines.append(f"inline void listen_{iface.name}(ShmRpcProxy& rpc, std::function<void(const {req_t_oneway}&)> handler) {{")
        lines.append(
            f"    rpc.register_oneway_method<{req_t_oneway}>({rpc_method}, [handler = std::move(handler)](const {req_t_oneway}* req) {{"
        )
        lines.append("        handler(*req);")
        lines.append("    });")
        lines.append("}")
        lines.append("")
        notify_lines = emit_notify_oneway_to_session(iface, m0, fbs_tables)
        if notify_lines:
            lines.extend(notify_lines)

    host_name = f"{iface.name}Host"
    lines.append(f"class {host_name} {{")
    lines.append("public:")
    lines.append(f"    explicit {host_name}({iface.name}& impl, bool debug = false)")
    lines.append(
        "        : service_(std::string(kChannelName), debug), impl_(impl), stub_(service_, impl_) {"
    )
    lines.append("        if (!service_.start()) {")
    lines.append(
        f'            throw std::runtime_error("{iface.name}Host: ShmRpcService::start failed");'
    )
    lines.append("        }")
    lines.append("    }")
    lines.append("")
    lines.append("    ShmRpcService& transport() { return service_; }")
    lines.append("")
    lines.append("private:")
    lines.append("    ShmRpcService service_;")
    lines.append(f"    {iface.name}& impl_;")
    lines.append(f"    {stub_name} stub_;")
    lines.append("};")
    lines.append("")

    proxy_name = f"{iface.name}Proxy"
    lines.append(f"class {proxy_name} {{")
    lines.append("public:")
    lines.append(f"    {proxy_name}() : {proxy_name}(false) {{}}")
    lines.append("")
    lines.append(f"    explicit {proxy_name}(bool debug)")
    lines.append("        : owned_transport_(std::make_unique<ShmRpcProxy>(std::string(kChannelName), debug)),")
    lines.append("          rpc_(owned_transport_.get()) {")
    lines.append("        if (!rpc_->start()) {")
    lines.append(
        f'            throw std::runtime_error("{iface.name}Proxy: ShmRpcProxy::start failed");'
    )
    lines.append("        }")
    lines.append("    }")
    lines.append("")
    lines.append(
        f"    explicit {proxy_name}(ShmRpcProxy& rpc) : owned_transport_(), rpc_(&rpc) {{}}  // caller must start() rpc"
    )
    lines.append("")
    lines.append("    ShmRpcProxy& transport() { return *rpc_; }")
    lines.append("")

    typed_emitted = False
    fbs_hint = spec.imports[0].path if spec.imports else ".fbs"
    for m in iface.methods:
        typed = emit_typed_proxy_methods(m, fbs_tables)
        if typed:
            if not typed_emitted:
                lines.append(
                    f"    // Typed helpers (built from {fbs_hint} via sidlc): no FlatBufferBuilder at call site."
                )
                typed_emitted = True
            lines.extend(typed)

    if typed_emitted:
        lines.append("    // Low-level: pre-serialized FlatBuffers payloads.")

    for m in iface.methods:
        rpc_method = f'"{iface.name}.{m.name}"'
        if is_legacy_method(m):
            if m.oneway:
                req_t = cpp_type(m.params[0].type_name)
                lines.append(f"    bool {m.name}Buffer(const uint8_t* req_buf, size_t req_size) {{")
                lines.append("        flatbuffers::Verifier req_verifier(req_buf, req_size);")
                lines.append(f"        if (!req_verifier.VerifyBuffer<{req_t}>()) {{")
                lines.append("            return false;")
                lines.append("        }")
                lines.append("        return rpc_->notify_remote(" + rpc_method + ", req_buf, req_size);")
                lines.append("    }")
                lines.append("")
            else:
                req_t = cpp_type(m.params[0].type_name)
                resp_t = cpp_type(m.return_type)
                lines.append(
                    f"    bool {m.name}Buffer(const uint8_t* req_buf, size_t req_size, std::vector<uint8_t>& response_bytes,"
                )
                lines.append(f"                    const {resp_t}*& response) {{")
                lines.append("        response = nullptr;")
                lines.append("        flatbuffers::Verifier req_verifier(req_buf, req_size);")
                lines.append(f"        if (!req_verifier.VerifyBuffer<{req_t}>()) {{")
                lines.append("            return false;")
                lines.append("        }")
                lines.append("        std::unique_ptr<uint8_t[]> raw;")
                lines.append("        size_t raw_size = 0;")
                lines.append(
                    "        if (!rpc_->call_remote("
                    + rpc_method
                    + ", req_buf, req_size, raw, raw_size)) {"
                )
                lines.append("            return false;")
                lines.append("        }")
                lines.append("        response_bytes.assign(raw.get(), raw.get() + raw_size);")
                lines.append("        flatbuffers::Verifier verifier(response_bytes.data(), response_bytes.size());")
                lines.append(f"        if (!verifier.VerifyBuffer<{resp_t}>()) {{")
                lines.append("            response_bytes.clear();")
                lines.append("            return false;")
                lines.append("        }")
                lines.append(f"        response = flatbuffers::GetRoot<{resp_t}>(response_bytes.data());")
                lines.append("        return true;")
                lines.append("    }")
                lines.append("")
        else:
            req_t = _iface_method_req_cpp(iface, m)
            if m.oneway:
                lines.append(f"    bool {m.name}Buffer(const uint8_t* req_buf, size_t req_size) {{")
                lines.append("        flatbuffers::Verifier req_verifier(req_buf, req_size);")
                lines.append(f"        if (!req_verifier.VerifyBuffer<{req_t}>()) {{")
                lines.append("            return false;")
                lines.append("        }")
                lines.append("        return rpc_->notify_remote(" + rpc_method + ", req_buf, req_size);")
                lines.append("    }")
                lines.append("")
            else:
                resp_t = _iface_method_resp_cpp(iface, m)
                lines.append(
                    f"    bool {m.name}Buffer(const uint8_t* req_buf, size_t req_size, std::vector<uint8_t>& response_bytes,"
                )
                lines.append(f"                    const {resp_t}*& response) {{")
                lines.append("        response = nullptr;")
                lines.append("        flatbuffers::Verifier req_verifier(req_buf, req_size);")
                lines.append(f"        if (!req_verifier.VerifyBuffer<{req_t}>()) {{")
                lines.append("            return false;")
                lines.append("        }")
                lines.append("        std::unique_ptr<uint8_t[]> raw;")
                lines.append("        size_t raw_size = 0;")
                lines.append(
                    "        if (!rpc_->call_remote("
                    + rpc_method
                    + ", req_buf, req_size, raw, raw_size)) {"
                )
                lines.append("            return false;")
                lines.append("        }")
                lines.append("        response_bytes.assign(raw.get(), raw.get() + raw_size);")
                lines.append("        flatbuffers::Verifier verifier(response_bytes.data(), response_bytes.size());")
                lines.append(f"        if (!verifier.VerifyBuffer<{resp_t}>()) {{")
                lines.append("            response_bytes.clear();")
                lines.append("            return false;")
                lines.append("        }")
                lines.append(f"        response = flatbuffers::GetRoot<{resp_t}>(response_bytes.data());")
                lines.append("        return true;")
                lines.append("    }")
                lines.append("")
    lines.append("private:")
    lines.append("    std::unique_ptr<ShmRpcProxy> owned_transport_;")
    lines.append("    ShmRpcProxy* rpc_;")
    lines.append("};")
    lines.append("")
    lines.append(ns_close(spec.package))
    lines.append("")
    lines.append(f"#endif  // {guard}")
    lines.append("")
    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate C++ Stub/Proxy from SIDL")
    parser.add_argument("input", help="Input .sidl file")
    parser.add_argument("--cpp-out", required=True, help="Output directory for generated .hpp")
    args = parser.parse_args()

    in_path = pathlib.Path(args.input)
    out_dir = pathlib.Path(args.cpp_out)
    if not in_path.exists():
        print(f"sidlc: input not found: {in_path}", file=sys.stderr)
        return 2

    text = in_path.read_text(encoding="utf-8")
    try:
        spec = parse_sidl(text)
    except ValueError as e:
        print(f"sidlc parse error: {e}", file=sys.stderr)
        return 3

    tables = load_fbs_tables(in_path.resolve(), spec.imports)
    try:
        validate_fbs_for_spec(spec, tables)
    except ValueError as e:
        print(f"sidlc validation error: {e}", file=sys.stderr)
        return 4

    out_dir.mkdir(parents=True, exist_ok=True)
    out_name = f"{spec.interface.name}.gen.hpp"
    out_path = out_dir / out_name
    out_path.write_text(generate_hpp(spec, in_path.name, in_path.resolve()), encoding="utf-8")
    print(f"Generated: {out_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
