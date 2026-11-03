# license:BSD-3-Clause
# copyright-holders:reyco
"""HD6309 test programs for the MAME reference traces (Task 24).

Every instruction is hand-assembled: each emit() carries the bytes and the
mnemonic as a comment, in MAME's disassembler syntax, so no assembler is needed.
The only arithmetic done here is branch offsets from labels and the table-driven
sweeps (indexed post-bytes, TFR/EXG register codes), which emit one hand-encoded
instruction per entry. regen.py checks every executed mnemonic against MAME's own
disassembly in the trace.

Memory map shared by all programs (all RAM in coco3h, all zeroed before a run):
  $0000        JMP $0F40      6309 trap vector ($FFF0 in the CoCo 3 ROM = $0000)
  $0F00-$0F6F  interrupt / trap / SWI handlers (see RUNTIME)
  $0F80-$0F87  handler counters: IRQ FIRQ NMI SWI SWI2 SWI3 TRAP
  $1F00-$24FF  data area (pattern-filled where a program says so)
  $3000-$30FF  direct page (DP = $30)
  $6000-$7BFF  program code (above every EA the indexed sweep can form)
  $7D00-$7FFF  stacks (U = $7E00, S = $7F00)
  $FEEE-$FEFF  JMP stubs the CoCo 3 ROM vectors point at
  $FFF0-$FFFF  vectors (ROM in MAME; listed so a flat test bus can copy them)
"""

ORG = 0x6000
S0, U0, DP0 = 0x7F00, 0x7E00, 0x30

# Regions compared at the end of every run (sparse: zero bytes are implied).
CHECKS = [(0x0F80, 0x08), (0x1F00, 0x600), (0x3000, 0x100), (0x7D00, 0x300)]

DEFAULT_REGS = dict(a=0x00, b=0x00, e=0x00, f=0x00, x=0x2000, y=0x2100, u=U0, s=S0,
                    dp=DP0, cc=0x50, v=0xA55A, md=0x00)

VECTORS = (0xFFF0, "00 00 FE EE FE F1 FE F4 FE F7 FE FA FE FD 8C 1B")


def hx(s):
    return bytes(int(t, 16) for t in s.split())


def h8(v):
    return "%02X" % (v & 0xFF)


def h16(v):
    return "%02X %02X" % ((v >> 8) & 0xFF, v & 0xFF)


def h32(v):
    return "%s %s" % (h16(v >> 16), h16(v))


class Prog:
    """One test program. body(p) is called twice so forward labels resolve."""

    def __init__(self, name, desc, md, body, regs=None, data=None, org=ORG):
        self.name, self.desc, self.md, self.org = name, desc, md, org
        self.regs = dict(DEFAULT_REGS)
        self.regs.update(regs or {})
        self.extra = list(data or [])        # (addr, bytes, comment)
        self.extra_code = {}                 # addr -> (comment, True) for code in extra
        self.labels = {}
        for npass in (1, 2):
            self.npass = npass
            self.pc = org
            self.lines = []                  # (addr, bytes, comment, executable)
            self._prologue()
            body(self)
            self.label("end")
            self.emit("20 FE", "BRA    $%04X" % self.pc)
        self.end = self.labels["end"]
        self.regs["pc"] = org

    # -- emission ---------------------------------------------------------
    def emit(self, hexbytes, comment, code=True):
        b = hx(hexbytes)
        self.lines.append((self.pc, b, comment, code))
        self.pc += len(b)

    def fcb(self, hexbytes, comment):
        self.emit(hexbytes, comment, code=False)

    def label(self, name):
        if self.npass == 1:
            self.labels[name] = self.pc
        else:
            assert self.labels[name] == self.pc, name

    def at(self, name):
        return self.labels.get(name, self.pc)

    def rel8(self, name, ilen):
        off = self.at(name) - (self.pc + ilen)
        if self.npass == 2:
            assert -128 <= off <= 127, (self.name, name, off)
        return h8(off)

    def rel16(self, name, ilen):
        return h16(self.at(name) - (self.pc + ilen))

    def _prologue(self):
        self.emit("10 CE " + h16(S0), "LDS    #$%04X" % S0)
        self.emit("11 3D " + h8(self.md), "LDMD   #$%02X" % self.md)

    # -- result -----------------------------------------------------------
    def code_bytes(self):
        out = bytearray()
        for _, b, _, _ in self.lines:
            out += b
        return bytes(out)

    def comments(self):
        out = {a: (c, code) for a, _, c, code in self.lines}
        out.update(self.extra_code)
        return out

    def memory(self):
        """Initial memory blocks: runtime, program, extra data, vectors."""
        blocks = list(RUNTIME)
        blocks.append((self.org, self.code_bytes(), "program"))
        for a, b, c in self.extra:
            blocks.append((a, b, c))
        blocks.append((VECTORS[0], hx(VECTORS[1]), "vectors (ROM in MAME)"))
        return blocks


# ---------------------------------------------------------------------------
# Runtime: handlers and stubs, identical in every program.
# ---------------------------------------------------------------------------
RUNTIME_SRC = [
    (0x0000, [("7E 0F 40", "JMP    $0F40      ; trap vector target")]),
    (0x0F00, [("7F FF 92", "CLR    $FF92      ; IRQ: GIME IRQ enables off (line drops)"),
              ("7C 0F 80", "INC    $0F80"),
              ("3B", "RTI")]),
    (0x0F10, [("7F FF 93", "CLR    $FF93      ; FIRQ: GIME FIRQ enables off"),
              ("7C 0F 81", "INC    $0F81"),
              ("3B", "RTI")]),
    (0x0F20, [("7F FF 40", "CLR    $FF40      ; NMI: FDC DDEN off gates NMI low"),
              ("7C 0F 82", "INC    $0F82"),
              ("3B", "RTI")]),
    (0x0F40, [("11 3C 80", "BITMD  #$80       ; trap: divide-by-zero flag"),
              ("11 3C 40", "BITMD  #$40       ; illegal-op flag"),
              ("7C 0F 86", "INC    $0F86"),
              ("3B", "RTI")]),
    (0x0F50, [("7C 0F 85", "INC    $0F85      ; SWI3"), ("3B", "RTI")]),
    (0x0F58, [("7C 0F 84", "INC    $0F84      ; SWI2"), ("3B", "RTI")]),
    (0x0F60, [("7C 0F 83", "INC    $0F83      ; SWI"), ("3B", "RTI")]),
    (0xFEEE, [("7E 0F 50", "JMP    $0F50      ; SWI3 stub"),
              ("7E 0F 58", "JMP    $0F58      ; SWI2 stub"),
              ("7E 0F 10", "JMP    $0F10      ; FIRQ stub"),
              ("7E 0F 00", "JMP    $0F00      ; IRQ stub"),
              ("7E 0F 60", "JMP    $0F60      ; SWI stub"),
              ("7E 0F 20", "JMP    $0F20      ; NMI stub")]),
]

RUNTIME = []
RUNTIME_COMMENTS = {}
for _base, _ins in RUNTIME_SRC:
    _a, _buf = _base, bytearray()
    for _h, _c in _ins:
        RUNTIME_COMMENTS[_a] = (_c, True)
        _b = hx(_h)
        _buf += _b
        _a += len(_b)
    RUNTIME.append((_base, bytes(_buf), "runtime"))


# ---------------------------------------------------------------------------
# Shared data blocks
# ---------------------------------------------------------------------------
def pattern(addr):
    """Data pattern: every byte is $10-$3F, so any two bytes read as a pointer
    land in RAM ($1010-$3F3F) and indirect modes never reach ROM or I/O."""
    return 0x10 + ((addr * 13 + (addr >> 8) * 7) % 0x30)


PATTERN = (0x1F00, bytes(pattern(a) for a in range(0x1F00, 0x2200)), "pattern $1F00-$21FF")

DP_DATA = (0x3000, hx("00 7F 80 FF 01 FE 55 AA 0F F0 80 00 7F FF 12 34 "
                      "A5 5A 00 01 FF FF 80 00 00 00 00 07 FF 9C 00 03"), "direct page data")


# ---------------------------------------------------------------------------
# Programs
# ---------------------------------------------------------------------------
def body_alu8(p):
    """Plain 6809 8- and 16-bit ALU, edge values, register and memory forms."""
    imm = [
        ("86 7F", "LDA    #$7F"), ("8B 01", "ADDA   #$01"), ("8B 80", "ADDA   #$80"),
        ("89 FF", "ADCA   #$FF"), ("89 00", "ADCA   #$00"), ("80 01", "SUBA   #$01"),
        ("82 00", "SBCA   #$00"), ("81 80", "CMPA   #$80"), ("86 80", "LDA    #$80"),
        ("80 01", "SUBA   #$01"), ("82 FF", "SBCA   #$FF"), ("84 0F", "ANDA   #$0F"),
        ("8A F0", "ORA    #$F0"), ("88 FF", "EORA   #$FF"), ("85 00", "BITA   #$00"),
        ("85 FF", "BITA   #$FF"), ("C6 FF", "LDB    #$FF"), ("CB 01", "ADDB   #$01"),
        ("C9 00", "ADCB   #$00"), ("C0 80", "SUBB   #$80"), ("C2 01", "SBCB   #$01"),
        ("C1 7F", "CMPB   #$7F"), ("C1 80", "CMPB   #$80"), ("C4 AA", "ANDB   #$AA"),
        ("CA 55", "ORB    #$55"), ("C8 0F", "EORB   #$0F"), ("C5 80", "BITB   #$80"),
        ("86 09", "LDA    #$09"), ("8B 08", "ADDA   #$08"), ("19", "DAA"),
        ("86 99", "LDA    #$99"), ("8B 01", "ADDA   #$01"), ("19", "DAA"),
        ("86 3A", "LDA    #$3A"), ("19", "DAA"), ("86 F5", "LDA    #$F5"),
        ("8B 07", "ADDA   #$07"), ("19", "DAA"),
    ]
    for h, c in imm:
        p.emit(h, c)
    # inherent A/B ops over edge values
    for val in (0x80, 0x00, 0x01, 0x7F, 0xFF):
        for reg, ld, base in (("A", "86", 0x40), ("B", "C6", 0x50)):
            p.emit("%s %s" % (ld, h8(val)), "LD%s    #$%02X" % (reg, val))
            for op, name in ((0x0, "NEG"), (0x3, "COM"), (0x4, "LSR"), (0x6, "ROR"),
                             (0x7, "ASR"), (0x8, "ASL"), (0x9, "ROL"), (0xA, "DEC"),
                             (0xC, "INC"), (0xD, "TST")):
                p.emit(h8(base + op), name + reg)
            p.emit("1A 01", "ORCC   #$01")
            p.emit(h8(base + 0x9), "ROL" + reg)
            p.emit(h8(base + 0x6), "ROR" + reg)
            p.emit(h8(base + 0xF), "CLR" + reg)
    # memory forms: direct, indexed, extended
    rmw = ((0x0, "NEG"), (0x3, "COM"), (0x4, "LSR"), (0x6, "ROR"), (0x7, "ASR"),
           (0x8, "ASL"), (0x9, "ROL"), (0xA, "DEC"), (0xC, "INC"), (0xD, "TST"), (0xF, "CLR"))
    for i, (op, name) in enumerate(rmw):
        p.emit("%s %s" % (h8(op), h8(i)), "%-6s <$%02X" % (name, i))
    p.emit("8E 30 00", "LDX    #$3000")
    for i, (op, name) in enumerate(rmw):
        p.emit("%s 88 %s" % (h8(0x60 + op), h8(i + 1)), "%-6s $%02X,X" % (name, i + 1))
    for i, (op, name) in enumerate(rmw):
        p.emit("%s 30 %s" % (h8(0x70 + op), h8(i + 2)), "%-6s $30%02X" % (name, i + 2))
    p.emit("86 FF", "LDA    #$FF")
    p.emit("C6 FF", "LDB    #$FF")
    p.emit("3D", "MUL")
    p.emit("86 0C", "LDA    #$0C")
    p.emit("C6 0B", "LDB    #$0B")
    p.emit("3D", "MUL")
    p.emit("4F", "CLRA")
    p.emit("3D", "MUL")
    p.emit("C6 80", "LDB    #$80")
    p.emit("1D", "SEX")
    p.emit("C6 7F", "LDB    #$7F")
    p.emit("1D", "SEX")
    p.emit("C6 F0", "LDB    #$F0")
    p.emit("3A", "ABX")
    # 8-bit memory operands
    for h, c in (("96 01", "LDA    <$01"), ("9B 02", "ADDA   <$02"), ("99 03", "ADCA   <$03"),
                 ("90 04", "SUBA   <$04"), ("92 05", "SBCA   <$05"), ("91 06", "CMPA   <$06"),
                 ("94 07", "ANDA   <$07"), ("9A 08", "ORA    <$08"), ("98 09", "EORA   <$09"),
                 ("95 0A", "BITA   <$0A"), ("97 40", "STA    <$40"), ("D6 02", "LDB    <$02"),
                 ("DB 03", "ADDB   <$03"), ("D7 41", "STB    <$41"), ("A6 84", "LDA    ,X"),
                 ("AB 01", "ADDA   $1,X"), ("A7 88 42", "STA    $42,X"), ("E6 02", "LDB    $2,X"),
                 ("E7 89 00 43", "STB    $0043,X"), ("B6 30 07", "LDA    $3007"),
                 ("BB 30 08", "ADDA   $3008"), ("B7 30 44", "STA    $3044"),
                 ("F6 30 09", "LDB    $3009"), ("F7 30 45", "STB    $3045")):
        p.emit(h, c)
    # 16-bit
    for h, c in (("CC 7F FF", "LDD    #$7FFF"), ("C3 00 01", "ADDD   #$0001"),
                 ("C3 80 00", "ADDD   #$8000"), ("83 00 01", "SUBD   #$0001"),
                 ("83 FF FF", "SUBD   #$FFFF"), ("10 83 80 00", "CMPD   #$8000"),
                 ("8E 12 34", "LDX    #$1234"), ("8C 12 34", "CMPX   #$1234"),
                 ("8C 12 35", "CMPX   #$1235"), ("10 8E 80 00", "LDY    #$8000"),
                 ("10 8C 7F FF", "CMPY   #$7FFF"), ("11 83 7E 00", "CMPU   #$7E00"),
                 ("11 8C 7F 00", "CMPS   #$7F00"), ("CE 7E 00", "LDU    #$7E00"),
                 ("DC 0C", "LDD    <$0C"), ("D3 0E", "ADDD   <$0E"), ("93 10", "SUBD   <$10"),
                 ("DD 50", "STD    <$50"), ("9E 0E", "LDX    <$0E"), ("9F 52", "STX    <$52"),
                 ("10 9E 10", "LDY    <$10"), ("10 9F 54", "STY    <$54"),
                 ("9C 52", "CMPX   <$52"), ("10 9C 54", "CMPY   <$54"),
                 ("10 93 50", "CMPD   <$50"), ("DE 0E", "LDU    <$0E"), ("DF 56", "STU    <$56"),
                 ("11 93 56", "CMPU   <$56"), ("CE 7E 00", "LDU    #$7E00"),
                 ("8E 30 00", "LDX    #$3000"), ("EC 0C", "LDD    $C,X"),
                 ("E3 0E", "ADDD   $E,X"), ("A3 88 10", "SUBD   $10,X"), ("ED 88 58", "STD    $58,X"),
                 ("FC 30 0C", "LDD    $300C"), ("F3 30 0E", "ADDD   $300E"),
                 ("B3 30 10", "SUBD   $3010"), ("FD 30 5A", "STD    $305A"),
                 ("BE 30 0E", "LDX    $300E"), ("BF 30 5C", "STX    $305C"),
                 ("BC 30 5C", "CMPX   $305C"), ("10 BE 30 10", "LDY    $3010"),
                 ("10 BF 30 5E", "STY    $305E"), ("FE 30 0C", "LDU    $300C"),
                 ("FF 30 60", "STU    $3060"), ("CE 7E 00", "LDU    #$7E00")):
        p.emit(h, c)


A_COL = ["SUBA", "CMPA", "SBCA", "SUBD", "ANDA", "BITA", "LDA", "STA",
         "EORA", "ADCA", "ORA", "ADDA", "CMPX", "JSR", "LDX", "STX"]
B_COL = ["SUBB", "CMPB", "SBCB", "ADDD", "ANDB", "BITB", "LDB", "STB",
         "EORB", "ADCB", "ORB", "ADDB", "LDD", "STD", "LDU", "STU"]


def body_alu_modes(p):
    """Every plain 6809 opcode of columns $9x-$Bx and $Dx-$Fx (direct, indexed,
    extended), so native-mode timing of old opcodes is covered column by column."""
    p.emit("8E 30 00", "LDX    #$3000")
    for col, base in ((A_COL, 0x90), (B_COL, 0xD0)):
        for mode, mb in (("dir", 0x00), ("idx", 0x10), ("ext", 0x20)):
            for lo in range(16):
                name = col[lo]
                if name == "JSR":
                    continue                          # in ctl
                op = h8(base + mb + lo)
                store = name.startswith("ST")
                a = (0x40 + lo + (0x10 if base == 0xD0 else 0) + (0x20 if mode == "ext" else 0)) if store else lo
                if mode == "dir":
                    p.emit("%s %s" % (op, h8(a)), "%-6s <$%02X" % (name, a))
                elif mode == "idx":
                    if store:
                        p.emit("%s 88 %s" % (op, h8(a - 0x20)), "%-6s $%02X,X" % (name, a - 0x20))
                    else:
                        p.emit("%s %s" % (op, h8(a)), "%-6s $%X,X" % (name, a))
                else:
                    p.emit("%s 30 %s" % (op, h8(a)), "%-6s $30%02X" % (name, a))
                if name == "LDX":
                    p.emit("8E 30 00", "LDX    #$3000")
                if name == "LDU":
                    p.emit("CE 7E 00", "LDU    #$7E00")


def body_alu(p):
    body_alu8(p)
    body_alu_modes(p)


def body_ctl(p):
    """Plain 6809 control flow, stack and SWI in both modes."""
    p.emit("12", "NOP")
    p.emit("1A 01", "ORCC   #$01")
    p.emit("1C FE", "ANDCC  #$FE")
    names = ["BRA", "BRN", "BHI", "BLS", "BCC", "BCS", "BNE", "BEQ",
             "BVC", "BVS", "BPL", "BMI", "BGE", "BLT", "BGT", "BLE"]
    for ccset in (0x00, 0x0F, 0x05, 0x0A, 0x08, 0x02, 0x04):
        p.emit("1C F0", "ANDCC  #$F0")
        if ccset:
            p.emit("1A " + h8(ccset), "ORCC   #$%02X" % ccset)
        for i, n in enumerate(names):
            # taken: skip the two NOPs
            p.emit("%s 02" % h8(0x20 + i), "%-6s $%04X" % (n, p.pc + 4))
            p.emit("12", "NOP")
            p.emit("12", "NOP")
        if ccset in (0x00, 0x0F, 0x05):
            for i, n in enumerate(names):
                if i == 0:
                    p.emit("16 00 02", "LBRA   $%04X" % (p.pc + 5))
                else:
                    p.emit("10 %s 00 02" % h8(0x20 + i), "L%-5s $%04X" % (n, p.pc + 6))
                p.emit("12", "NOP")
                p.emit("12", "NOP")
    # subroutines
    p.emit("20 " + p.rel8("past_sub", 2), "BRA    $%04X" % p.at("past_sub"))
    p.label("sub")
    p.emit("39", "RTS")
    p.label("subpuls")
    p.emit("35 80", "PULS   PC")
    p.label("past_sub")
    p.emit("8D " + p.rel8("sub", 2), "BSR    $%04X" % p.at("sub"))
    p.emit("17 " + p.rel16("sub", 3), "LBSR   $%04X" % p.at("sub"))
    p.emit("BD " + h16(p.at("sub")), "JSR    $%04X" % p.at("sub"))
    p.emit("8E " + h16(p.at("sub")), "LDX    #$%04X" % p.at("sub"))
    p.emit("AD 84", "JSR    ,X")
    p.emit("AD 9F " + h16(0x2200), "JSR    [$2200]")
    p.emit("8D " + p.rel8("subpuls", 2), "BSR    $%04X" % p.at("subpuls"))
    p.emit("9D F0", "JSR    <$F0")               # $30F0: RTS (program data)
    p.emit("0E F1", "JMP    <$F1")               # $30F1: JMP back to the next line
    p.label("jback")
    p.emit("8E " + h16(p.at("j1")), "LDX    #$%04X" % p.at("j1"))
    p.emit("6E 84", "JMP    ,X")
    p.label("j1")
    p.emit("7E " + h16(p.at("j2")), "JMP    $%04X" % p.at("j2"))
    p.label("j2")
    # stack: PSHS/PULS, PSHU/PULU, every register
    p.emit("CC 12 34", "LDD    #$1234")
    p.emit("8E 56 78", "LDX    #$5678")
    p.emit("10 8E 9A BC", "LDY    #$9ABC")
    p.emit("1F 8B", "TFR    A,DP")
    for m in (0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x7F, 0x06, 0x30):
        p.emit("34 " + h8(m), "PSHS   #$%02X" % m)
        p.emit("35 " + h8(m), "PULS   #$%02X" % m)
    for m in (0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x7F, 0x06, 0x30):
        p.emit("36 " + h8(m), "PSHU   #$%02X" % m)
        p.emit("37 " + h8(m), "PULU   #$%02X" % m)
    p.emit("34 7F", "PSHS   #$7F")
    p.emit("4F", "CLRA")
    p.emit("5F", "CLRB")
    p.emit("35 7F", "PULS   #$7F")
    p.emit("86 30", "LDA    #$30")
    p.emit("1F 8B", "TFR    A,DP")
    # basic EXG/TFR
    for h, c in (("1E 89", "EXG    A,B"), ("1E 12", "EXG    X,Y"), ("1E 03", "EXG    D,U"),
                 ("1F 01", "TFR    D,X"), ("1F 98", "TFR    B,A"), ("1F 23", "TFR    Y,U"),
                 ("CE 7E 00", "LDU    #$7E00")):
        p.emit(h, c)
    # LEA
    for h, c in (("30 01", "LEAX   $1,X"), ("30 1F", "LEAX   -$1,X"), ("31 88 80", "LEAY   -$80,X"),
                 ("33 C9 00 10", "LEAU   $0010,U"), ("32 E8 F0", "LEAS   -$10,S"),
                 ("32 E8 10", "LEAS   $10,S"), ("8E 00 00", "LDX    #$0000"),
                 ("30 84", "LEAX   ,X"), ("30 01", "LEAX   $1,X")):
        p.emit(h, c)
    # software interrupts and RTI
    p.emit("3F", "SWI")
    p.emit("10 3F", "SWI2")
    p.emit("11 3F", "SWI3")
    p.emit("1C AF", "ANDCC  #$AF")
    p.emit("3F", "SWI")
    p.emit("1A 50", "ORCC   #$50")


def body_imm(p):
    """OIM/AIM/EIM/TIM (direct, indexed, extended), SEXW, LDQ #, LDMD, BITMD."""
    for h, c in (("01 0F 00", "OIM    #$0F;<$00"), ("02 F0 00", "AIM    #$F0;<$00"),
                 ("05 FF 00", "EIM    #$FF;<$00"), ("0B 80 00", "TIM    #$80;<$00"),
                 ("0B 00 00", "TIM    #$00;<$00"), ("02 00 01", "AIM    #$00;<$01"),
                 ("01 80 01", "OIM    #$80;<$01"), ("05 80 01", "EIM    #$80;<$01"),
                 ("0B 7F 03", "TIM    #$7F;<$03"),
                 ("8E 30 00", "LDX    #$3000"),
                 ("61 01 84", "OIM    #$01;,X"), ("62 00 01", "AIM    #$00;$1,X"),
                 ("65 80 88 10", "EIM    #$80;$10,X"), ("6B 7F 84", "TIM    #$7F;,X"),
                 ("6B 80 02", "TIM    #$80;$2,X"), ("61 FF 89 00 20", "OIM    #$FF;$0020,X"),
                 ("65 0F 80", "EIM    #$0F;,X+"), ("62 F0 9F 30 0E", "AIM    #$F0;[$300E]"),
                 ("71 80 30 20", "OIM    #$80;$3020"), ("72 81 30 20", "AIM    #$81;$3020"),
                 ("75 81 30 20", "EIM    #$81;$3020"), ("7B 01 30 20", "TIM    #$01;$3020"),
                 ("7B 00 30 20", "TIM    #$00;$3020"),
                 ("CD 12 34 56 78", "LDQ    #$12345678"), ("CD 80 00 00 00", "LDQ    #$80000000"),
                 ("CD 00 00 00 00", "LDQ    #$00000000"), ("CD 00 00 00 01", "LDQ    #$00000001"),
                 ("CD 12 34 80 00", "LDQ    #$12348000"), ("14", "SEXW"),
                 ("CD 12 34 7F FF", "LDQ    #$12347FFF"), ("14", "SEXW"),
                 ("CD 12 34 00 00", "LDQ    #$12340000"), ("14", "SEXW"),
                 ("CD FF FF 00 00", "LDQ    #$FFFF0000"), ("14", "SEXW"),
                 ("11 3C 01", "BITMD  #$01"), ("11 3C 02", "BITMD  #$02"),
                 ("11 3C C0", "BITMD  #$C0"),
                 ("11 3D 01", "LDMD   #$01"), ("12", "NOP"), ("11 3C 01", "BITMD  #$01"),
                 ("CC 00 00", "LDD    #$0000"), ("11 3D 00", "LDMD   #$00"), ("12", "NOP"),
                 ("11 3D 03", "LDMD   #$03"), ("12", "NOP"), ("11 3D 02", "LDMD   #$02"),
                 ("12", "NOP"), ("11 3D " + h8(p.md), "LDMD   #$%02X" % p.md)):
        p.emit(h, c)


def body_page2(p):
    """Page 2 6309 ops: register-register, W stack ops, D and W inherent, 16-bit
    memory ops in all modes, LDQ/STQ."""
    ops = ["ADDR", "ADCR", "SUBR", "SBCR", "ANDR", "ORR", "EORR", "CMPR"]
    rn = ["D", "X", "Y", "U", "S", "PC", "W", "V", "A", "B", "CC", "DP", "0", "0", "E", "F"]
    # No 8-bit source CC, DP or 0 (e.g. $C8 = 0,A): MAME's 8-bit read_operand()
    # has no case for them and stops with fatalerror("Unexpected").
    pairs = [0x01, 0x12, 0x60, 0x76, 0x06, 0x89, 0xEF, 0xFE, 0xC1, 0x8C, 0x81, 0x18,
             0xA0, 0xE1, 0x1F, 0xB2, 0x98, 0x9B, 0x0A, 0x8A]
    for i, op in enumerate(ops):
        p.emit("CD 12 34 56 78", "LDQ    #$12345678")
        p.emit("8E 80 01", "LDX    #$8001")
        p.emit("10 8E FF FF", "LDY    #$FFFF")
        p.emit("1A 01", "ORCC   #$01")
        for pb in pairs:
            if pb in (0x9B, 0xB2) and op in ("ADDR", "ADCR", "SUBR", "SBCR", "ORR", "EORR"):
                continue  # keep DP and Y usable; covered by ANDR/CMPR
            if pb == 0x0A and op not in ("ANDR", "CMPR"):
                continue  # CC destination: only AND (keeps I/F) and CMP (flags only)
            p.emit("10 %s %s" % (h8(0x30 + i), h8(pb)),
                   "%-6s %s,%s" % (op, rn[pb >> 4], rn[pb & 15]))
        p.emit("86 30", "LDA    #$30")
        p.emit("1F 8B", "TFR    A,DP")
        p.emit("1A 50", "ORCC   #$50")
    # register-register with PC destination: ADDR W,PC skips two NOPs
    p.emit("10 86 00 02", "LDW    #$0002")
    p.emit("10 30 65", "ADDR   W,PC")
    p.emit("12", "NOP")
    p.emit("12", "NOP")
    # W stack ops
    p.emit("10 86 AB CD", "LDW    #$ABCD")
    p.emit("10 38", "PSHSW")
    p.emit("10 3A", "PSHUW")
    p.emit("10 5F", "CLRW")
    p.emit("10 39", "PULSW")
    p.emit("10 4F", "CLRD")
    p.emit("10 5F", "CLRW")
    p.emit("10 3B", "PULUW")
    # D and W inherent over edge values
    inh = ((0x0, "NEG"), (0x3, "COM"), (0x4, "LSR"), (0x6, "ROR"), (0x7, "ASR"),
           (0x8, "ASL"), (0x9, "ROL"), (0xA, "DEC"), (0xC, "INC"), (0xD, "TST"))
    for val in (0x8000, 0x0000, 0x0001, 0x7FFF, 0xFFFF):
        p.emit("CC " + h16(val), "LDD    #$%04X" % val)
        p.emit("10 86 " + h16(val), "LDW    #$%04X" % val)
        for op, n in inh:
            p.emit("10 %s" % h8(0x40 + op), n + "D")
            p.emit("10 %s" % h8(0x50 + op), n + "W")
        p.emit("1A 01", "ORCC   #$01")
        p.emit("10 49", "ROLD")
        p.emit("10 59", "ROLW")
        p.emit("10 46", "RORD")
        p.emit("10 56", "RORW")
    p.emit("10 4F", "CLRD")
    p.emit("10 5F", "CLRW")
    # 16-bit memory ops, immediate / direct / indexed / extended
    m16 = [(0x80, "SUBW"), (0x81, "CMPW"), (0x82, "SBCD"), (0x83, "CMPD"), (0x84, "ANDD"),
           (0x85, "BITD"), (0x86, "LDW"), (0x88, "EORD"), (0x89, "ADCD"), (0x8A, "ORD"),
           (0x8B, "ADDW"), (0x8C, "CMPY")]
    p.emit("CC 80 01", "LDD    #$8001")
    p.emit("10 86 7F FE", "LDW    #$7FFE")
    for op, n in m16:
        p.emit("10 %s 80 01" % h8(op), "%-6s #$8001" % n)
    p.emit("8E 30 00", "LDX    #$3000")
    for k, (op, n) in enumerate(m16):
        p.emit("10 %s %s" % (h8(op + 0x10), h8(0x0C + 2 * (k % 4))), "%-6s <$%02X" % (n, 0x0C + 2 * (k % 4)))
        p.emit("10 %s 0C" % h8(op + 0x20), "%-6s $C,X" % n)
        p.emit("10 %s 30 %s" % (h8(op + 0x30), h8(0x10 + 2 * (k % 4))), "%-6s $30%02X" % (n, 0x10 + 2 * (k % 4)))
    for h, c in (("10 8E 12 34", "LDY    #$1234"), ("10 9E 0E", "LDY    <$0E"),
                 ("10 AE 0C", "LDY    $C,X"), ("10 BE 30 10", "LDY    $3010"),
                 ("10 86 BE EF", "LDW    #$BEEF"), ("10 97 70", "STW    <$70"),
                 ("10 A7 88 72", "STW    $72,X"), ("10 B7 30 74", "STW    $3074"),
                 ("10 AF 88 7A", "STY    $7A,X"),
                 ("10 5F", "CLRW"), ("10 B7 30 76", "STW    $3076"),
                 ("CD 89 AB CD EF", "LDQ    #$89ABCDEF"), ("10 DD 78", "STQ    <$78"),
                 ("10 ED 88 7C", "STQ    $7C,X"), ("10 FD 30 80", "STQ    $3080"),
                 ("CD 00 00 00 00", "LDQ    #$00000000"), ("10 FD 30 84", "STQ    $3084"),
                 ("10 DC 0C", "LDQ    <$0C"), ("10 EC 88 10", "LDQ    $10,X"),
                 ("10 FC 30 78", "LDQ    $3078"), ("10 FC 30 84", "LDQ    $3084"),
                 ("10 CE 7F 00", "LDS    #$7F00"), ("10 DF 88", "STS    <$88"),
                 ("10 DE 88", "LDS    <$88"), ("10 EF 88 6A", "STS    $6A,X"),
                 ("10 EE 88 6A", "LDS    $6A,X"), ("10 FF 30 8C", "STS    $308C"),
                 ("10 FE 30 8C", "LDS    $308C")):
        p.emit(h, c)


def body_page3(p):
    """Page 3 6309 ops: E and F registers, CMPU/CMPS, MULD/DIVD/DIVQ in every mode."""
    for val in (0x80, 0x00, 0x7F, 0xFF):
        p.emit("11 86 " + h8(val), "LDE    #$%02X" % val)
        p.emit("11 C6 " + h8(val), "LDF    #$%02X" % val)
        for op, n in ((0x3, "COM"), (0xA, "DEC"), (0xC, "INC"), (0xD, "TST")):
            p.emit("11 " + h8(0x40 + op), n + "E")
            p.emit("11 " + h8(0x50 + op), n + "F")
        p.emit("11 4F", "CLRE")
        p.emit("11 5F", "CLRF")
    p.emit("8E 30 00", "LDX    #$3000")
    for reg, base in (("E", 0x80), ("F", 0xC0)):
        imm = [(base + 0x6, "LD", 0x7F), (base + 0xB, "ADD", 0x01), (base + 0x0, "SUB", 0x01),
               (base + 0x1, "CMP", 0x80), (base + 0xB, "ADD", 0x80), (base + 0x0, "SUB", 0x7F)]
        for op, n, v in imm:
            p.emit("11 %s %s" % (h8(op), h8(v)), "%-6s #$%02X" % (n + reg, v))
        for k, (op, n) in enumerate(((0x6, "LD"), (0xB, "ADD"), (0x0, "SUB"), (0x1, "CMP"), (0x7, "ST"))):
            d = 0x90 + 2 * k + (1 if reg == "F" else 0)
            src = 0x01 + k
            a = d if n == "ST" else src
            p.emit("11 %s %s" % (h8(base + 0x10 + op), h8(a)), "%-6s <$%02X" % (n + reg, a))
            a2 = d - 0x30 if n == "ST" else src + 1
            p.emit("11 %s 88 %s" % (h8(base + 0x20 + op), h8(a2)), "%-6s $%02X,X" % (n + reg, a2))
            a3 = d + 0x20 if n == "ST" else src + 2
            p.emit("11 %s 30 %s" % (h8(base + 0x30 + op), h8(a3)), "%-6s $30%02X" % (n + reg, a3))
    for h, c in (("CE 7E 00", "LDU    #$7E00"), ("11 83 7E 00", "CMPU   #$7E00"),
                 ("11 93 0C", "CMPU   <$0C"), ("11 A3 0C", "CMPU   $C,X"), ("11 B3 30 0E", "CMPU   $300E"),
                 ("11 8C 7F 00", "CMPS   #$7F00"), ("11 9C 0C", "CMPS   <$0C"),
                 ("11 AC 0C", "CMPS   $C,X"), ("11 BC 30 0E", "CMPS   $300E")):
        p.emit(h, c)
    # MULD, DIVD, DIVQ in each addressing mode (edge values are in divmul)
    for h, c in (("CC 01 23", "LDD    #$0123"), ("11 8F 00 45", "MULD   #$0045"),
                 ("CC 80 00", "LDD    #$8000"), ("11 9F 0C", "MULD   <$0C"),
                 ("CC FF FF", "LDD    #$FFFF"), ("11 AF 0C", "MULD   $C,X"),
                 ("CC 12 34", "LDD    #$1234"), ("11 BF 30 0E", "MULD   $300E"),
                 ("CC 00 64", "LDD    #$0064"), ("11 8D 07", "DIVD   #$07"),
                 ("CC 00 64", "LDD    #$0064"), ("11 9D 1B", "DIVD   <$1B"),
                 ("CC 00 64", "LDD    #$0064"), ("11 AD 88 1D", "DIVD   $1D,X"),
                 ("CC FF 9C", "LDD    #$FF9C"), ("11 BD 30 1B", "DIVD   $301B"),
                 ("CD 00 01 00 00", "LDQ    #$00010000"), ("11 8E 01 00", "DIVQ   #$0100"),
                 ("CD 00 00 30 39", "LDQ    #$00003039"), ("11 9E 1E", "DIVQ   <$1E"),
                 ("CD 00 00 30 39", "LDQ    #$00003039"), ("11 AE 88 1E", "DIVQ   $1E,X"),
                 ("CD FF FF CF C7", "LDQ    #$FFFFCFC7"), ("11 BE 30 1C", "DIVQ   $301C")):
        p.emit(h, c)


def body_divmul(p):
    """DIVD/DIVQ/MULD edge cases: signs, range and 2's complement overflow,
    divide by zero (trap to $FFF0)."""
    for d, n in ((0x0064, 0x07), (0xFF9C, 0x07), (0x0064, 0xF9), (0xFF9C, 0xF9),
                 (0x7FFF, 0x02), (0x8000, 0x02), (0x00C8, 0x01), (0xFF80, 0x01),
                 (0x007F, 0x01), (0xFF81, 0xFF), (0x0080, 0xFF), (0x0000, 0x05),
                 (0x0005, 0x0A), (0xFFFB, 0x0A), (0x0100, 0x02), (0x00FF, 0xFF),
                 (0x1234, 0x00)):
        p.emit("CC " + h16(d), "LDD    #$%04X" % d)
        p.emit("11 8D " + h8(n), "DIVD   #$%02X" % n)
    for q, n in ((0x00000064, 0x0007), (0xFFFFFF9C, 0x0007), (0x00000064, 0xFFF9),
                 (0xFFFFFF9C, 0xFFF9), (0x7FFFFFFF, 0x0002), (0x80000000, 0x0002),
                 (0x00008000, 0x0001), (0xFFFF8000, 0x0001), (0x00007FFF, 0x0001),
                 (0xFFFF8001, 0xFFFF), (0x00008000, 0xFFFF), (0x00000000, 0x0005),
                 (0x00000005, 0x000A), (0x0001FFFF, 0x0002), (0x12345678, 0x0000)):
        p.emit("CD " + h32(q), "LDQ    #$%08X" % q)
        p.emit("11 8E " + h16(n), "DIVQ   #$%04X" % n)
    for d, n in ((0x7FFF, 0x7FFF), (0x8000, 0x8000), (0xFFFF, 0x0001), (0x0000, 0x1234),
                 (0x8000, 0x7FFF), (0xFFFF, 0xFFFF), (0x0100, 0x0100)):
        p.emit("CC " + h16(d), "LDD    #$%04X" % d)
        p.emit("11 8F " + h16(n), "MULD   #$%04X" % n)


def body_bitops(p):
    """BAND..BIEOR, LDBT, STBT with CC, A and B, several bit positions."""
    names = ["BAND", "BIAND", "BOR", "BIOR", "BEOR", "BIEOR", "LDBT", "STBT"]
    rn = ["CC", "A", "B", "inv"]
    p.emit("86 5A", "LDA    #$5A")
    p.emit("C6 A5", "LDB    #$A5")
    combos = [(1, 0, 0), (1, 7, 7), (2, 3, 4), (2, 0, 7), (0, 0, 0), (0, 2, 3), (1, 4, 1)]
    for i, n in enumerate(names):
        for k, (r, sb, db) in enumerate(combos):
            if r == 0 and n in ("LDBT", "BIOR", "BOR") and db in (4, 6):
                continue  # don't touch I/F through CC
            pb = (r << 6) | (sb << 3) | db
            addr = 0x10 + (k + i) % 4
            p.emit("11 %s %s %s" % (h8(0x30 + i), h8(pb), h8(addr)),
                   "%-6s %s,%d,%d,$%02X" % (n, rn[r], sb, db, addr))
        p.emit("1A 50", "ORCC   #$50")


def idx_operand(pb, k):
    """Extra bytes and comment for indexed post-byte pb (k varies offsets)."""
    r = "XYUS"[(pb >> 5) & 3]
    if not pb & 0x80:
        off = pb & 0x1F
        off = off - 32 if off & 0x10 else off
        return "", ("%s$%X,%s" % ("-" if off < 0 else "", abs(off), r))
    low = pb & 0x1F
    ind = bool(pb & 0x10)
    n8 = 0x10 if k & 1 else 0xF0
    n16 = 0x0020 if k & 1 else 0xFFE0
    w_modes = {0x8F: ",W", 0x90: "[,W]", 0xAF: "$%04X,W", 0xB0: "[$%04X,W]",
               0xCF: ",W++", 0xD0: "[,W++]", 0xEF: ",--W", 0xF0: "[,--W]"}
    if pb in w_modes:
        t = w_modes[pb]
        if "%04X" in t:
            sn = (n16 ^ 0x8000) - 0x8000
            return h16(n16), t.replace("$%04X", "%s$%04X") % ("-" if sn < 0 else "", abs(sn))
        return "", t
    base = low & 0x0F
    def wrap(s):
        return "[%s]" % s if ind else s
    if (pb & 0x9F) == 0x9F:
        return h16(0x2010 + k), "[$%04X]" % (0x2010 + k)
    t = {0x0: ",%s+", 0x1: ",%s++", 0x2: ",-%s", 0x3: ",--%s", 0x4: ",%s", 0x5: "B,%s",
         0x6: "A,%s", 0x7: "E,%s", 0xA: "F,%s", 0xB: "D,%s", 0xE: "W,%s"}
    if base in t:
        return "", wrap(t[base] % r)
    if base == 0x8:
        return h8(n8), wrap("%s$%02X,%s" % ("-" if n8 & 0x80 else "", abs((n8 ^ 0x80) - 0x80), r))
    if base == 0x9:
        return h16(n16), wrap("%s$%04X,%s" % ("-" if n16 & 0x8000 else "", abs((n16 ^ 0x8000) - 0x8000), r))
    raise ValueError(pb)


def body_indexed(p):
    """Every indexed post-byte $00-$FF through LDA (reads only), including the W
    modes and the E/F/W accumulator offsets. PC-relative forms point at an
    inline pointer just behind the instruction. The four illegal post-bytes ($92 $B2 $D2 $F2: [,R+])
    run last, as their traps push onto S."""
    p.emit("10 86 21 80", "LDW    #$2180")        # E,R = R+$21, F,R = R-$80, W,R < $6000
    p.emit("CC 00 10", "LDD    #$0010")
    p.emit("8E 20 00", "LDX    #$2000")
    p.emit("10 8E 20 40", "LDY    #$2040")
    p.emit("CE 20 80", "LDU    #$2080")
    p.emit("10 CE 20 C0", "LDS    #$20C0")
    illegal = [0x92, 0xB2, 0xD2, 0xF2]
    order = [pb for pb in range(256) if pb not in illegal] + illegal
    for k, pb in enumerate(order):
        if pb in illegal:
            p.emit("A6 " + h8(pb), "LDA    illegal post-byte $%02X" % pb)
            continue
        low = pb & 0x1F
        if pb & 0x80 and low in (0x0C, 0x0D, 0x1C, 0x1D):
            # PC-relative: an inline pointer just behind the instruction
            ptr = 0x2050 + 2 * (k & 7)
            p.emit("20 02", "BRA    $%04X" % (p.pc + 4))
            p.fcb(h16(ptr), "FDB    $%04X (pointer for n,PC)" % ptr)
            if low in (0x0C, 0x1C):
                cmt = "-$05,PC"
                p.emit("A6 %s FB" % h8(pb), "LDA    " + ("[%s]" % cmt if pb & 0x10 else cmt))
            else:
                cmt = "-$0006,PC"
                p.emit("A6 %s FF FA" % h8(pb), "LDA    " + ("[%s]" % cmt if pb & 0x10 else cmt))
            continue
        extra, cmt = idx_operand(pb, k)
        p.emit(("A6 %s %s" % (h8(pb), extra)).strip(), "LDA    " + cmt)
    # LEA with the W modes and accumulator offsets shows the EA directly
    for h, c in (("10 86 21 00", "LDW    #$2100"), ("30 8F", "LEAX   ,W"),
                 ("31 AF 00 10", "LEAY   $0010,W"), ("33 CF", "LEAU   ,W++"),
                 ("30 EF", "LEAX   ,--W"), ("31 87", "LEAY   E,X"), ("33 8A", "LEAU   F,X"),
                 ("30 8E", "LEAX   W,X"), ("10 CE 7F 00", "LDS    #$7F00")):
        p.emit(h, c)


def body_tfrexg(p):
    """TFR and EXG with every register code 0-F as source and destination
    (PC destination separately, with controlled values)."""
    rn = ["D", "X", "Y", "U", "S", "PC", "W", "V", "A", "B", "CC", "DP", "0", "0", "E", "F"]

    def reload():
        for h, c in (("CD 11 22 33 44", "LDQ    #$11223344"), ("8E BB CC", "LDX    #$BBCC"),
                     ("1F 17", "TFR    X,V"), ("8E 55 66", "LDX    #$5566"),
                     ("10 8E 77 88", "LDY    #$7788"), ("CE 99 AA", "LDU    #$99AA"),
                     ("10 CE 7F 00", "LDS    #$7F00"), ("1C 00", "ANDCC  #$00"),
                     ("1A 50", "ORCC   #$50")):
            p.emit(h, c)

    for opc, n in ((0x1F, "TFR"), (0x1E, "EXG")):
        for src in range(16):
            if n == "EXG" and src == 5:
                continue
            reload()
            for dst in range(16):
                if dst == 5:
                    continue
                p.emit("%s %s" % (h8(opc), h8(src << 4 | dst)), "%-6s %s,%s" % (n, rn[src], rn[dst]))
        p.emit("86 30", "LDA    #$30")
        p.emit("1F 8B", "TFR    A,DP")
    # PC as destination
    p.emit("1A 50", "ORCC   #$50")
    for r, ld, size in (("D", "CC", 3), ("X", "8E", 3), ("Y", "10 8E", 4), ("U", "CE", 3),
                        ("W", "10 86", 4)):
        tgt = p.pc + size + 2 + 2           # skip the two NOPs after the TFR
        p.emit("%s %s" % (ld, h16(tgt)), "LD%-4s #$%04X" % (r, tgt))
        p.emit("1F %s" % h8(rn.index(r) << 4 | 5), "TFR    %s,PC" % r)
        p.emit("12", "NOP")
        p.emit("12", "NOP")
    tgt = p.pc + 3 + 2 + 2
    p.emit("8E " + h16(tgt), "LDX    #$%04X" % tgt)
    p.emit("1F 17", "TFR    X,V")
    p.emit("1F 75", "TFR    V,PC")
    p.emit("12", "NOP")
    p.emit("12", "NOP")
    tgt = p.pc + 3 + 2 + 2
    p.emit("8E " + h16(tgt), "LDX    #$%04X" % tgt)
    p.emit("1E 15", "EXG    X,PC")
    p.emit("12", "NOP")
    p.emit("12", "NOP")
    tgt = p.pc + 4 + 2 + 2
    p.emit("10 8E " + h16(tgt), "LDY    #$%04X" % tgt)
    p.emit("1E 52", "EXG    PC,Y")
    p.emit("12", "NOP")
    p.emit("12", "NOP")
    p.emit("10 CE 7F 00", "LDS    #$7F00")


def body_tfm(p):
    """TFM in all four forms, with D/X/Y/U/S, W = 0, and an invalid register (trap)."""
    for h, c in (("8E 1F 00", "LDX    #$1F00"), ("10 8E 22 00", "LDY    #$2200"),
                 ("10 86 00 10", "LDW    #$0010"), ("11 38 12", "TFM    X+,Y+"),
                 ("8E 1F 2F", "LDX    #$1F2F"), ("10 8E 22 3F", "LDY    #$223F"),
                 ("10 86 00 10", "LDW    #$0010"), ("11 39 12", "TFM    X-,Y-"),
                 ("8E 1F 40", "LDX    #$1F40"), ("10 8E 22 40", "LDY    #$2240"),
                 ("10 86 00 08", "LDW    #$0008"), ("11 3A 12", "TFM    X+,Y"),
                 ("8E 1F 50", "LDX    #$1F50"), ("10 8E 22 50", "LDY    #$2250"),
                 ("10 86 00 20", "LDW    #$0020"), ("11 3B 12", "TFM    X,Y+"),
                 ("CC 1F 60", "LDD    #$1F60"), ("CE 22 80", "LDU    #$2280"),
                 ("10 86 00 04", "LDW    #$0004"), ("11 38 03", "TFM    D+,U+"),
                 ("CE 1F 70", "LDU    #$1F70"), ("10 8E 22 90", "LDY    #$2290"),
                 ("10 86 00 04", "LDW    #$0004"), ("11 38 32", "TFM    U+,Y+"),
                 ("10 CE 1F 80", "LDS    #$1F80"), ("8E 22 A0", "LDX    #$22A0"),
                 ("10 86 00 03", "LDW    #$0003"), ("11 39 41", "TFM    S-,X-"),
                 ("10 CE 22 B0", "LDS    #$22B0"), ("CC 1F 90", "LDD    #$1F90"),
                 ("10 86 00 03", "LDW    #$0003"), ("11 3B 04", "TFM    D,S+"),
                 ("10 CE 7F 00", "LDS    #$7F00"),
                 ("10 5F", "CLRW"), ("11 38 12", "TFM    X+,Y+"),
                 ("8E 1F 00", "LDX    #$1F00"), ("10 8E 22 C0", "LDY    #$22C0"),
                 ("10 86 00 01", "LDW    #$0001"), ("11 38 11", "TFM    X+,X+"),
                 ("10 86 00 01", "LDW    #$0001"), ("11 38 16", "TFM    X+,inv+"),
                 ("10 86 00 01", "LDW    #$0001"), ("11 3A 51", "TFM    inv+,X"),
                 ("10 5F", "CLRW"), ("11 38 56", "TFM    inv+,inv+"),
                 ("8E 1F 00", "LDX    #$1F00"), ("10 8E 1F 01", "LDY    #$1F01"),
                 ("10 86 00 08", "LDW    #$0008"), ("11 38 12", "TFM    X+,Y+")):
        p.emit(h, c)


def gime_irq_on(p):
    p.emit("86 FC", "LDA    #$FC")
    p.emit("B7 FF 90", "STA    $FF90      ; GIME INIT0: IEN|FEN (BASIC had $CC)")


def mul_sled(p, n=8):
    for _ in range(n):
        p.emit("3D", "MUL")


def body_tfm_irq(p):
    """TFM interrupted part-way by IRQ, then by FIRQ, and resumed after RTI."""
    gime_irq_on(p)
    for h, c in (("8E 1F 00", "LDX    #$1F00"), ("10 8E 22 00", "LDY    #$2200"),
                 ("10 86 00 80", "LDW    #$0080"), ("1C EF", "ANDCC  #$EF"),
                 ("86 10", "LDA    #$10"), ("B7 FF 92", "STA    $FF92      ; HBORD -> IRQ"),
                 ("11 38 12", "TFM    X+,Y+"), ("1A 50", "ORCC   #$50"),
                 ("8E 1F 80", "LDX    #$1F80"), ("10 8E 22 FF", "LDY    #$22FF"),
                 ("10 86 00 60", "LDW    #$0060"), ("1C BF", "ANDCC  #$BF"),
                 ("86 10", "LDA    #$10"), ("B7 FF 93", "STA    $FF93      ; HBORD -> FIRQ"),
                 ("11 39 12", "TFM    X-,Y-"), ("1A 50", "ORCC   #$50"),
                 ("8E 20 00", "LDX    #$2000"), ("10 8E 24 00", "LDY    #$2400"),
                 ("10 86 00 60", "LDW    #$0060"), ("1C EF", "ANDCC  #$EF"),
                 ("86 10", "LDA    #$10"), ("B7 FF 92", "STA    $FF92      ; HBORD -> IRQ"),
                 ("11 3B 12", "TFM    X,Y+"), ("1A 50", "ORCC   #$50"),
                 ("8E 20 40", "LDX    #$2040"), ("10 8E 24 80", "LDY    #$2480"),
                 ("10 86 00 40", "LDW    #$0040"), ("1C BF", "ANDCC  #$BF"),
                 ("86 10", "LDA    #$10"), ("B7 FF 93", "STA    $FF93      ; HBORD -> FIRQ"),
                 ("12", "NOP"), ("12", "NOP"), ("12", "NOP"),
                 ("11 3A 12", "TFM    X+,Y"), ("1A 50", "ORCC   #$50")):
        p.emit(h, c)


def body_int(p):
    """IRQ, FIRQ, NMI entry and RTI (MD as set by the prologue), IRQ and FIRQ
    pending together, SWI/SWI2/SWI3."""
    gime_irq_on(p)
    p.emit("1C AF", "ANDCC  #$AF")
    p.emit("CD 12 34 56 78", "LDQ    #$12345678")
    p.emit("86 10", "LDA    #$10")
    p.emit("B7 FF 92", "STA    $FF92      ; HBORD -> IRQ")
    mul_sled(p)
    p.emit("86 10", "LDA    #$10")
    p.emit("B7 FF 93", "STA    $FF93      ; HBORD -> FIRQ")
    mul_sled(p)
    p.emit("86 20", "LDA    #$20")
    p.emit("B7 FF 40", "STA    $FF40      ; FDC DDEN: INTRQ reaches NMI")
    p.emit("86 D8", "LDA    #$D8")
    p.emit("B7 FF 48", "STA    $FF48      ; WD1793 force interrupt, immediate")
    mul_sled(p)
    p.emit("86 10", "LDA    #$10")
    p.emit("B7 FF 93", "STA    $FF93      ; HBORD -> FIRQ")
    p.emit("B7 FF 92", "STA    $FF92      ; HBORD -> IRQ")
    mul_sled(p, 12)
    p.emit("3F", "SWI")
    p.emit("10 3F", "SWI2")
    p.emit("11 3F", "SWI3")
    p.emit("1A 50", "ORCC   #$50")


ILLEGAL_P0 = [0x15, 0x18, 0x1B, 0x38, 0x3E, 0x41, 0x42, 0x45, 0x4B, 0x4E, 0x51, 0x52,
              0x55, 0x5B, 0x5E, 0x87, 0x8F, 0xC7, 0xCF]
ILLEGAL_P2 = [0x00, 0x10, 0x11, 0x20, 0x3C, 0x41, 0x4B, 0x51, 0x87, 0x8D, 0x8F, 0xC0,
              0xCC, 0xFB]
ILLEGAL_P3 = [0x00, 0x10, 0x11, 0x3E, 0x40, 0x44, 0x50, 0x82, 0x84, 0xC3, 0xCC, 0xFF]


def body_illegal(p):
    """Illegal opcodes on pages 0, 2 and 3 trap to $FFF0 (handler returns past them)."""
    for op in ILLEGAL_P0:
        p.emit(h8(op), "illegal $%02X" % op)
    for op in ILLEGAL_P2:
        p.emit("10 " + h8(op), "illegal $10 $%02X" % op)
    for op in ILLEGAL_P3:
        p.emit("11 " + h8(op), "illegal $11 $%02X" % op)
    p.emit("12", "NOP")


def programs():
    out = []
    both = [
        ("alu", "plain 6809 ALU ops, edge values, every $9x-$Bx/$Dx-$Fx opcode", body_alu, [DP_DATA]),
        ("ctl", "plain 6809 branches, subroutines, stack, LEA, SWI/RTI", body_ctl, []),
        ("imm", "OIM/AIM/EIM/TIM, SEXW, LDQ #, LDMD, BITMD", body_imm, [DP_DATA]),
        ("page2", "page-2 6309 ops: register-register, W stack, D/W inherent, 16-bit memory, LDQ/STQ",
         body_page2, [DP_DATA]),
        ("page3", "page-3 6309 ops: E/F, CMPU/CMPS, MULD/DIVD/DIVQ all modes", body_page3, [DP_DATA]),
        ("divmul", "DIVD/DIVQ/MULD signs, overflow, divide by zero", body_divmul, []),
        ("bitops", "BAND..BIEOR, LDBT, STBT", body_bitops, [DP_DATA]),
        ("indexed", "every indexed post-byte $00-$FF incl. W modes and E/F/W offsets",
         body_indexed, [PATTERN]),
        ("tfrexg", "TFR/EXG with every register code pair", body_tfrexg, []),
        ("tfm", "TFM four forms, every register, W=0, invalid register trap", body_tfm, [PATTERN]),
        ("tfmirq", "TFM interrupted by IRQ and FIRQ part-way, resumed", body_tfm_irq, [PATTERN]),
        ("illegal", "illegal opcode traps on pages 0/2/3", body_illegal, []),
    ]
    for base, desc, body, data in both:
        for md, mname in ((0, "emu"), (1, "nat")):
            p = Prog("%s_%s" % (base, mname), "%s (%s mode)" % (desc, "emulation" if md == 0 else "native"),
                     md, body, data=data)
            if base == "ctl":
                sub, jb = p.labels["sub"], p.labels["jback"]
                p.extra = [(0x2200, bytes([sub >> 8, sub & 0xFF]), "JSR [$2200] pointer"),
                           (0x30F0, bytes([0x39, 0x7E, jb >> 8, jb & 0xFF]), "RTS; JMP back (JSR/JMP direct)")]
                p.extra_code = {0x30F0: ("RTS", True), 0x30F1: ("JMP    $%04X" % jb, True)}
            out.append(p)
    for md, desc in ((0, "emulation"), (1, "native"), (2, "emulation, FIRQ saves entire state"),
                     (3, "native, FIRQ saves entire state")):
        out.append(Prog("int_md%d" % md, "IRQ/FIRQ/NMI entry and RTI, SWI/SWI2/SWI3 (MD=$%02X: %s)" % (md, desc),
                        md, body_int))
    return out


if __name__ == "__main__":
    for p in programs():
        print("%-14s %04X-%04X %5d bytes  %s" % (p.name, p.org, p.end + 1, p.end + 2 - p.org, p.desc))
