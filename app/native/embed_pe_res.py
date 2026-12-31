"""Embed compiled Windows .res (RT_ICON, RT_GROUP_ICON, RT_VERSION) into a PE executable via Win32 UpdateResourceW."""
import ctypes
import struct
import sys
from pathlib import Path

kernel32 = ctypes.windll.kernel32
kernel32.BeginUpdateResourceW.argtypes = [ctypes.c_wchar_p, ctypes.c_bool]
kernel32.BeginUpdateResourceW.restype = ctypes.c_void_p
kernel32.UpdateResourceW.argtypes = [
    ctypes.c_void_p,
    ctypes.c_void_p,
    ctypes.c_void_p,
    ctypes.c_uint16,
    ctypes.c_void_p,
    ctypes.c_uint32,
]
kernel32.UpdateResourceW.restype = ctypes.c_bool
kernel32.EndUpdateResourceW.argtypes = [ctypes.c_void_p, ctypes.c_bool]
kernel32.EndUpdateResourceW.restype = ctypes.c_bool


def _read_res_id(buf: bytes, pos: int):
    first = struct.unpack_from("<H", buf, pos)[0]
    if first == 0xFFFF:
        return struct.unpack_from("<H", buf, pos + 2)[0], pos + 4
    chars = []
    while True:
        ch = struct.unpack_from("<H", buf, pos)[0]
        pos += 2
        if ch == 0:
            break
        chars.append(chr(ch))
    return "".join(chars), pos


def parse_res(res_path: Path):
    buf = res_path.read_bytes()
    pos = 0
    entries = []
    while pos + 8 <= len(buf):
        data_size, header_size = struct.unpack_from("<II", buf, pos)
        hdr_start = pos
        cur = pos + 8
        res_type, cur = _read_res_id(buf, cur)
        res_name, cur = _read_res_id(buf, cur)
        if cur % 4 != 0:
            cur += 4 - (cur % 4)
        _data_ver, _mem_flags, lang_id, _ver, _chars = struct.unpack_from("<IHHII", buf, cur)
        data_start = hdr_start + header_size
        data_end = data_start + data_size
        if not (data_size == 0 and res_type == 0 and res_name == 0):
            entries.append((res_type, res_name, lang_id, buf[data_start:data_end]))
        pos = (data_end + 3) & ~3
    return entries


def _make_ptr(val):
    if isinstance(val, int):
        return ctypes.c_void_p(val)
    return ctypes.cast(ctypes.c_wchar_p(val), ctypes.c_void_p)


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: embed_pe_res.py <target.exe> <source.res>", file=sys.stderr)
        return 2
    exe_path = Path(sys.argv[1]).resolve()
    res_path = Path(sys.argv[2]).resolve()
    entries = parse_res(res_path)
    if not entries:
        print("error: no resources parsed from", res_path, file=sys.stderr)
        return 1

    handle = kernel32.BeginUpdateResourceW(str(exe_path), False)
    if not handle:
        raise ctypes.WinError()
    ok = False
    try:
        for res_type, res_name, lang_id, data in entries:
            buf = ctypes.create_string_buffer(data, len(data))
            if not kernel32.UpdateResourceW(
                handle, _make_ptr(res_type), _make_ptr(res_name), lang_id, buf, len(data)
            ):
                raise ctypes.WinError()
        ok = True
    finally:
        if not kernel32.EndUpdateResourceW(handle, not ok):
            raise ctypes.WinError()

    print(f"EMBED_PE_RES_OK: {len(entries)} resources embedded into {exe_path.name}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
