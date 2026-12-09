#!/usr/bin/env python3
"""Build the small JH7110 FDT used by the host-side PCIe model."""
import struct
import sys

BEGIN, END_NODE, PROP, END = 1, 2, 3, 9
strings = {}
blob = bytearray()

def nameoff(name):
    if name not in strings:
        strings[name] = sum(len(s) + 1 for s in strings)
    return strings[name]

def align4():
    while len(blob) % 4:
        blob.append(0)

def node(name):
    blob.extend(struct.pack(">I", BEGIN) + name.encode() + b"\0")
    align4()

def end_node():
    blob.extend(struct.pack(">I", END_NODE))

def prop(name, data):
    blob.extend(struct.pack(">III", PROP, len(data), nameoff(name)))
    blob.extend(data)
    align4()

def u32(*xs):
    return b"".join(struct.pack(">I", x & 0xffffffff) for x in xs)

def u64(*xs):
    return b"".join(struct.pack(">Q", x & 0xffffffffffffffff) for x in xs)

def cells(xs):
    return u32(*xs)

def text(s):
    return s.encode() + b"\0"

def strings_list(xs):
    return b"".join(text(x) for x in xs)

# The properties are the ones rv_fdt_read and the JH7110 host consume.
# They use Linux's split syscrg/stgcrg local clock and reset numbering.
node("")
prop("compatible", strings_list(["starfive,visionfive-v2", "starfive,jh7110"]))
prop("#address-cells", u32(2)); prop("#size-cells", u32(2))
prop("model", text("StarFive VisionFive V2"))

node("chosen")
prop("stdout-path", text("/soc/serial@10000000:115200"))
prop("bootargs", text("usb=1"))
end_node()

node("cpus")
prop("#address-cells", u32(1)); prop("#size-cells", u32(0))
prop("timebase-frequency", u32(4000000))
node("cpu@1")
prop("device_type", text("cpu")); prop("reg", u32(1))
prop("compatible", text("sifive,u74-mc")); prop("riscv,isa", text("rv64imafdc"))
prop("riscv,isa-base", text("rv64i")); prop("mmu-type", text("riscv,sv39"))
node("interrupt-controller")
prop("compatible", text("riscv,cpu-intc")); prop("phandle", u32(1))
end_node(); end_node(); end_node()

node("memory@40000000")
prop("device_type", text("memory"))
prop("reg", u64(0x40000000) + u64(0x20000000))
end_node()

node("soc")
prop("compatible", strings_list(["simple-bus"]))
prop("#address-cells", u32(2)); prop("#size-cells", u32(2))
prop("ranges", b"")

node("serial@10000000")
prop("compatible", strings_list(["snps,dw-apb-uart", "ns16550a"]))
prop("reg", u64(0x10000000) + u64(0x1000))
prop("clock-frequency", u32(24000000)); prop("reg-shift", u32(2)); prop("reg-io-width", u32(4))
end_node()

node("syscrg@13020000")
prop("compatible", strings_list(["starfive,jh7110-syscrg"]))
prop("reg", u64(0x13020000) + u64(0x1000)); prop("phandle", u32(0x10))
end_node()

node("stgcrg@10230000")
prop("compatible", strings_list(["starfive,jh7110-stgcrg"]))
prop("reg", u64(0x10230000) + u64(0x1000)); prop("phandle", u32(0x11))
end_node()

node("stg-syscon@10240000")
prop("compatible", strings_list(["syscon"]))
prop("reg", u64(0x10240000) + u64(0x1000)); prop("phandle", u32(0x12))
end_node()

node("sys-syscon@13030000")
prop("compatible", strings_list(["syscon"]))
prop("reg", u64(0x13030000) + u64(0x1000)); prop("phandle", u32(0x13))
end_node()

node("gpio@13040000")
prop("compatible", strings_list(["starfive,jh7110-sys-pinctrl"]))
prop("reg", u64(0x13040000) + u64(0x1000)); prop("phandle", u32(0x14))
end_node()

node("pciephy@10210000")
prop("compatible", strings_list(["starfive,jh7110-pcie-phy"]))
prop("reg", u64(0x10210000) + u64(0x1000)); prop("phandle", u32(0x15))
prop("starfive,stg-syscon", u32(0x12, 0x148, 0x1f4))
prop("starfive,sys-syscon", u32(0x13, 0x18))
end_node()

node("pcie@2b000000")
prop("compatible", strings_list(["starfive,jh7110-pcie"]))
prop("reg", u64(0x940000000) + u64(0x01000000) + u64(0x2b000000) + u64(0x00100000))
prop("reg-names", strings_list(["cfg", "apb"]))
prop("linux,pci-domain", u32(0))
prop("#address-cells", u32(3)); prop("#size-cells", u32(2))
prop("device_type", text("pci"))
prop("clocks", u32(0x10, 96, 0x11, 10, 0x11, 8, 0x11, 9))
prop("resets", u32(0x11, 11, 0x11, 12, 0x11, 13, 0x11, 14, 0x11, 15, 0x11, 16))
prop("starfive,stg-syscon", u32(0x12))
prop("perst-gpios", u32(0x14, 26, 1))
prop("enable-gpios", u32(0x14, 32, 0))
prop("phys", u32(0x15))
prop("ranges", u32(0x82000000, 0, 0x30000000, 0, 0x30000000, 0, 0x08000000,
                   0xc3000000, 9, 0x00000000, 9, 0x00000000, 0, 0x40000000))
end_node()
end_node()
end_node()
blob.extend(struct.pack(">I", END))

# Intern names in first-use order, matching nameoff's offsets.
strtab = bytearray()
for name in sorted(strings, key=strings.get):
    assert len(strtab) == strings[name]
    strtab.extend(name.encode() + b"\0")

reserve = struct.pack(">QQQQ", 0, 0, 0, 0)
header_size = 40
off_struct = (header_size + len(reserve) + 7) & ~7
off_strings = off_struct + len(blob)
total = off_strings + len(strtab)
head = struct.pack(">10I", 0xd00dfeed, total, off_struct, off_strings, 40, 17, 16, 1,
                   len(strtab), len(blob))
out = bytearray(head) + reserve
while len(out) < off_struct:
    out.append(0)
out.extend(blob + strtab)
open(sys.argv[1], "wb").write(out)
