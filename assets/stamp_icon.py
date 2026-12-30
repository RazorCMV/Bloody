"""stamp_icon.py app.exe app.ico: puts the icon and version details into the built program."""
import ctypes, os, re, struct, sys
from ctypes import wintypes

exe, ico = sys.argv[1], open(sys.argv[2], "rb").read()
k = ctypes.WinDLL("kernel32", use_last_error=True)
k.BeginUpdateResourceW.restype = wintypes.HANDLE
k.BeginUpdateResourceW.argtypes = [wintypes.LPCWSTR, wintypes.BOOL]
k.UpdateResourceW.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p, wintypes.WORD, ctypes.c_void_p, wintypes.DWORD]
k.EndUpdateResourceW.argtypes = [wintypes.HANDLE, wintypes.BOOL]

h = k.BeginUpdateResourceW(exe, False)
if not h:
    raise ctypes.WinError(ctypes.get_last_error())
count = struct.unpack_from("<H", ico, 4)[0]
group = struct.pack("<HHH", 0, 1, count)
for i in range(count):
    entry = ico[6 + 16 * i:22 + 16 * i]
    size, at = struct.unpack_from("<II", entry, 8)
    data = ico[at:at + size]
    if not k.UpdateResourceW(h, 3, i + 1, 1033, data, len(data)):
        raise ctypes.WinError(ctypes.get_last_error())
    group += entry[:12] + struct.pack("<H", i + 1)
if not k.UpdateResourceW(h, 14, 1, 1033, group, len(group)):
    raise ctypes.WinError(ctypes.get_last_error())

def block(key, value=b"", kids=(), text=False):
    """One node of a version resource: length, value length, type, name, value, children."""
    def pad(b):
        return b + bytes(-len(b) % 4)
    body = pad(bytes(6) + (key + "\0").encode("utf-16le")) + value
    for kid in kids:
        body = pad(body) + kid
    return struct.pack("<HHH", len(body), len(value) // 2 if text else len(value), int(text)) + body[6:]

name = os.path.splitext(os.path.basename(exe))[0].capitalize()
package = os.path.join(os.path.dirname(os.path.abspath(exe)), "package.blood")
version = re.search(r'version: "([^"]+)"', open(package, encoding="utf-8").read()).group(1)
a, b, c = (int(n) for n in version.split("."))
fixed = struct.pack("<13I", 0xFEEF04BD, 0x10000, a << 16 | b, c << 16, a << 16 | b, c << 16, 0x3F, 0, 0x40004, 1, 0, 0, 0)
strings = [block(key, (value + "\0").encode("utf-16le"), text=True) for key, value in (
    ("FileDescription", name), ("ProductName", name), ("FileVersion", version), ("ProductVersion", version),
    ("OriginalFilename", name.lower() + ".exe"), ("LegalCopyright", "MIT License"))]
info = block("VS_VERSION_INFO", fixed, (
    block("StringFileInfo", kids=[block("040904B0", kids=strings, text=True)], text=True),
    block("VarFileInfo", kids=[block("Translation", struct.pack("<HH", 0x409, 1200))], text=True)))
if not k.UpdateResourceW(h, 16, 1, 1033, info, len(info)):
    raise ctypes.WinError(ctypes.get_last_error())
if not k.EndUpdateResourceW(h, False):
    raise ctypes.WinError(ctypes.get_last_error())

# Blood links console programs, so Windows opens a terminal beside them: mark this one as windowed.
with open(exe, "r+b") as f:
    f.seek(0x3C)
    at = struct.unpack("<I", f.read(4))[0] + 24 + 68
    f.seek(at)
    if struct.unpack("<H", f.read(2))[0] == 3:
        f.seek(at)
        f.write(struct.pack("<H", 2))
