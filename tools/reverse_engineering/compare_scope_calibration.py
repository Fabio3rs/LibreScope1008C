"""Compare Scope.exe calibration instructions with the reconstructed model."""
import argparse
import hashlib
from pathlib import Path
import struct

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32
from unicorn.x86_const import UC_X86_REG_ESP, UC_X86_REG_EAX, UC_X86_REG_ECX, UC_X86_REG_EIP

def load(machine, path, expected_sha256):
    contents = path.read_bytes()
    if hashlib.sha256(contents).hexdigest() != expected_sha256:
        raise SystemExit(f"Unexpected binary revision: {path}")
    pe = pefile.PE(data=contents)
    base = pe.OPTIONAL_HEADER.ImageBase
    machine.mem_map(base, (pe.OPTIONAL_HEADER.SizeOfImage + 4095) & ~4095)
    machine.mem_write(base, pe.get_memory_mapped_image())
    return base

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("scope", type=Path)
parser.add_argument("usb_dll", type=Path)
args = parser.parse_args()

machine = Uc(UC_ARCH_X86, UC_MODE_32)
load(machine, args.scope, "aada415a9b864592ce670bca061e23dd4e2ef46a319b03713a07e63d3903dab9")
dll = load(machine, args.usb_dll, "c4e15d775b9b8286473fa63cf0650321066825f3b4d1c18c28dda89809ac9117")
machine.mem_write(0x486200, struct.pack("<I", dll + 0x4410))
machine.mem_map(0x20000000, 0x10000)
amplitude, offsets, stop, stack = 0x20001000, 0x20002000, 0x20003000, 0x2000f000
words = [0] * 92
words[:4] = [-728, -1078, -1315, -1675]
for index, value in zip((4,12,20,28,36,44),(104,408,717,-93,-262,-360)):
    words[index] = value
for index, value in zip((68,76,52,60,84),(369,623,-124,-317,-481)):
    words[index] = value
machine.mem_write(amplitude, struct.pack("<92h", *words))
table = [0] * 64
table[40] = 184
table[48] = 139
table[56] = 505
machine.mem_write(offsets, struct.pack("<64H", *table))

def emulate(x, index, gain):
    machine.mem_write(stack, struct.pack("<IIIIfII", stop, x & 0xffff, index, amplitude, gain, 0, offsets))
    machine.reg_write(UC_X86_REG_ESP, stack)
    machine.emu_start(0x406380, stop, count=1000)
    return struct.unpack("<i", struct.pack("<I", machine.reg_read(UC_X86_REG_EAX)))[0]

def interpolate(x, a, b, g1, g2):
    return x * (g1 + (x-a)/(b-a)*(g2-g1))

def model(x, index, gain):
    if index == 1:
        if x >= 0:
            if x <= 104: return x * 308/104
            if x <= 408: return interpolate(x,104,408,308/104,1026/408)
            if x <= 717: return interpolate(x,408,717,1026/408,1642/717)
            return x * 1642/717
        if x >= -93: return x * (308/93)
        if x >= -262: return interpolate(x,-93,-262,308/93,1026/262)
        if x >= -360: return interpolate(x,-262,-360,1026/262,1642/360)
        return x * (1642/360)
    if index == 4:
        if 0 <= x <= 139: return x * gain
        if 139 < x <= 369: return interpolate(x,139,369,gain,513/369)
        if 369 < x <= 623: return interpolate(x,369,623,513/369,820.8/623)
        if x > 623: return x * 820.8/623
        if x >= -124: return x * (-205/-124)
        if x >= -317: return interpolate(x,-124,-317,-205/-124,-615.6/-317)
        if x >= -481: return interpolate(x,-317,-481,-615.6/-317,-1231.8/-481)
        return x * (-1231.8/-481)
    if x > -728: return x * gain
    if x > -1078: return interpolate(x,-728,-1078,gain,-1024/-1078)
    if x > -1315: return interpolate(x,-1078,-1315,-1024/-1078,-1229/-1315)
    return interpolate(x,-1315,-1675,-1229/-1315,-1536/-1675)

# The double model intentionally exposes the three known Float32 truncation differences.
expected_differences = {
    1: [(-360, -1641, -1642), (717, 1641, 1642)],
    4: [],
    8: [(-1826, -1660, -1661)],
}
for index, gain in ((1, 513/184), (4, 205.2/139), (8, 513/505)):
    diffs=[]
    for x in range(-2048,2048):
        actual=emulate(x,index,gain)
        predicted=int(model(x,index,gain))
        if actual != predicted: diffs.append((x,actual,predicted))
    print(index, "4096 cases, mismatches", diffs)
    if diffs != expected_differences[index]:
        raise SystemExit(f"Unexpected calibration differences for index {index}")

# Exercise the caller with a preallocated output buffer and no frame allocation.
machine.mem_write(0x4861FC, struct.pack("<I", dll + 0x45C0))
channel_object = 0x20004000
input_buffer = 0x20005000
output_buffer = 0x20007000
adc_codes = tuple(range(4096))
machine.mem_write(input_buffer, struct.pack("<4096H", *adc_codes))
windows = (
    (1892, 513 / 184, (5.0, 2.5)),
    (1921, 205.2 / 139, (10.0, 5.0, 2.5)),
    (1987, 513 / 505, (10.0, 5.0, 2.5, 1.0)),
)
index = 0
for zero, gain, zooms in windows:
    for zoom in zooms:
        corrected = [emulate(code - zero, index, gain) for code in adc_codes]
        for inverted in (False, True):
            machine.mem_write(channel_object + 4, struct.pack("<I", output_buffer))
            machine.mem_write(channel_object + 0x24, struct.pack("<I", int(inverted)))
            machine.mem_write(stack, struct.pack(
                "<IIIIfIIII", stop, input_buffer, len(adc_codes), zero, gain,
                index, amplitude, 0, offsets,
            ))
            machine.reg_write(UC_X86_REG_ESP, stack)
            machine.reg_write(UC_X86_REG_ECX, channel_object)
            machine.emu_start(0x406910, stop, count=1_000_000)
            if machine.reg_read(UC_X86_REG_EIP) != stop:
                raise SystemExit(f"Calibration caller did not return for index {index}")
            actual = struct.unpack("<4096H", machine.mem_read(output_buffer, 8192))
            sign = -1 if inverted else 1
            expected = tuple((sign * int(sample * zoom)) & 0xffff for sample in corrected)
            if actual != expected:
                raise SystemExit(f"Unexpected output words for index {index}, inverted={inverted}")
        print(index, "caller: 8192 output words matched")
        index += 1
