"""Minimal ELF32 little-endian reader for the firmware's own tools and tests (sections and symbols)."""
import struct


class Elf32:
    def __init__(self, path):
        with open(path, "rb") as f:
            self.data = f.read()
        d = self.data
        if d[:4] != b"\x7fELF" or d[4] != 1 or d[5] != 1:
            raise ValueError(f"{path}: not a little-endian ELF32 file")
        (self.e_type, self.e_machine, _, self.e_entry, _, e_shoff, _, _, _, _, e_shentsize, e_shnum,
         e_shstrndx) = struct.unpack_from("<HHIIIIIHHHHHH", d, 16)
        raw = [struct.unpack_from("<IIIIIIIIII", d, e_shoff + i * e_shentsize) for i in range(e_shnum)]
        names = raw[e_shstrndx]
        self.sections = []
        for name, typ, flags, addr, off, size, link, info, align, entsize in raw:
            self.sections.append({
                "name": self._str(names[4], name), "type": typ, "flags": flags, "addr": addr,
                "offset": off, "size": size, "link": link, "entsize": entsize})
        self.symbols = []
        for s in self.sections:
            if s["type"] != 2:  # SHT_SYMTAB
                continue
            strtab = self.sections[s["link"]]["offset"]
            for i in range(s["size"] // 16):
                name, value, size, info, other, shndx = struct.unpack_from("<IIIBBH", d, s["offset"] + 16 * i)
                self.symbols.append({
                    "name": self._str(strtab, name), "value": value, "size": size,
                    "bind": info >> 4, "type": info & 0xF, "shndx": shndx})

    def _str(self, base, off):
        end = self.data.index(b"\0", base + off)
        return self.data[base + off:end].decode()

    def section(self, name):
        for s in self.sections:
            if s["name"] == name:
                return s
        return None

    def section_bytes(self, name):
        s = self.section(name)
        return self.data[s["offset"]:s["offset"] + s["size"]]

    def symbol(self, name):
        for s in self.symbols:
            if s["name"] == name:
                return s
        return None

    def functions(self):
        return [s for s in self.symbols if s["type"] == 2 and s["name"]]  # STT_FUNC


STB_GLOBAL, STB_WEAK = 1, 2
