#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""place.py — lay the compiled EEPROM engine out anew: sfp_i2c_tc.c as compiled -> sfp_i2c_tc.S, the file the build assembles.

WHY. The engine answers inside one low phase of the router's clock (5 us at 100 kHz), from caches it shares with two busy CPUs. Each
32-byte line of code that has to come from RAM on the way from a clock's fall to the ACK costs about 0.15 us, so what decides whether
the ACK is in time is how many lines that way touches. The compiler lays a function out as its source reads: the rare branches lie
between the instructions every read runs. Here the code every read runs is packed together, the rest is put aside.

WHAT IT DOES. The compiler's assembly is cut into basic blocks; the blocks are written in the order place.order gives. No instruction is
changed but the jumps this needs: a branch around its neighbour is inverted when its target now follows, a jump to the block that now
follows is dropped, a jump is added where a block's successor lies elsewhere. Delay slots are written out as the assembler filled them,
so the result does not depend on the assembler's own scheduling.

place.order belongs to ONE compiled form of the engine (its `code` line). When the source or the compiler changes that form, this
script stops: the numbers would name other blocks. The order is then to be found anew.

usage  place.py COMPILED.s COMPILED.text place.order OUT.S     (build_engine.sh CC OBJCOPY OUTDIR place)
       place.py --blocks COMPILED.s                            the blocks, one a line: name, instructions, how it ends
COMPILED.text: the .text bytes of the object assembled from COMPILED.s.
exit   0 written · 1 the order is not for this code · 2 something here cannot be read · 3 usage"""
import hashlib, re, sys

INVERSE = {"beq": "bne", "bne": "beq", "bltz": "bgez", "bgez": "bltz", "blez": "bgtz", "bgtz": "blez"}
BRANCHES = set(INVERSE) | {b + "l" for b in INVERSE}
JUMPS = BRANCHES | {"b", "j", "jr", "jal"}
TEXT_AT = 0xC0		# where engine.ld puts .text's own code in the image (behind the header)
LINK_TEXT = 0x83F00000 + TEXT_AT


class Broken(Exception):
    pass


class Block:
    def __init__(self, fn, no):
        self.fn, self.no, self.labels, self.ins, self.end = fn, no, [], [], None	# end: (kind, index in ins, target)

    @property
    def name(self):
        return "%s.%d" % (self.fn.split(".")[0], self.no)

    @property
    def label(self):
        return "$L%s_%d" % (self.fn.split(".")[0], self.no)


def parse(text):
    """-> (data lines, blocks, compiler). An instruction is (its text, True when the assembler may fill its delay slot itself)"""
    data, blocks, fn, cur, slot, ident = [], [], None, None, False, ""
    reorder = True
    for line in text.split("\n"):
        quoted = re.match(r"\s*\.(ascii|ident)\b", line)	# the only lines a # is not a comment in
        t = line.strip() if quoted else line.split("#")[0].strip()
        if t.startswith(".ident"):
            ident = t.split('"')[1]
        if fn is None:
            m = re.match(r"\.ent\s+(\S+)", t)
            if m:
                fn, reorder, cur = m[1], True, Block(m[1], 0)
                blocks.append(cur)
            elif re.match(r"\.(local|comm|rdata|ascii|byte|half|word|space|globl)\b|[A-Za-z_]\w*:$|\.type\s+\S+ @object|\.size\s+\w+, \d+$", t):
                data.append(line.rstrip() if quoted else line.split("#")[0].rstrip())
            elif t and not re.match(r"\.(file|section|previous|nan|module|text|align|set|type|size|ident)\b|\*", t):
                raise Broken("a line outside the functions: %s" % line)
            continue
        if t.startswith(".end"):
            fn = None
            continue
        if t.startswith(".set"):
            reorder = {"reorder": True, "noreorder": False}.get(t.split()[1], reorder)
            continue
        if not t or re.match(r"\.(frame|mask|fmask|type)\b", t):
            continue
        m = re.match(r"(\S+):$", t)
        if m:
            if m[1] == fn:
                continue
            if slot:
                raise Broken("a label in a delay slot: %s" % t)
            if cur.ins:
                cur = Block(fn, cur.no + 1)
                blocks.append(cur)
            cur.labels.append(m[1])
            continue
        if t.startswith("."):
            raise Broken("a directive inside %s: %s" % (fn, t))
        if cur.end and not slot:
            cur = Block(fn, cur.no + 1)
            blocks.append(cur)
        cur.ins.append((re.sub(r"\s+", " ", t), reorder))
        if slot:
            slot = False
            continue
        op, _, args = cur.ins[-1][0].partition(" ")
        kind = "branch" if op in BRANCHES else "jump" if op in ("b", "j") else "return" if op == "jr" else None
        if kind:
            cur.end = (kind, len(cur.ins) - 1, args.split(",")[-1].strip())
            slot = not reorder
        elif op.startswith("b") and op not in ("break",) or op in ("jalr", "bal"):
            raise Broken("a branch this script does not know: %s" % t)
    if not blocks or not ident:
        raise Broken("no function, or no compiler's name, in the assembly")
    return data, blocks, ident


def jumps(word):
    """does this instruction have a delay slot?"""
    op = word >> 26
    return op in (1, 2, 3, 4, 5, 6, 7, 20, 21, 22, 23) or op == 0 and word & 0x3F in (8, 9)


def fill_slots(blocks, code):
    """write out the delay slots the assembler fills itself: with nothing, or with the instruction in front of the jump"""
    words = [int.from_bytes(code[i:i + 4], "big") for i in range(0, len(code) - 3, 4)]
    slots = [words[i + 1] for i, w in enumerate(words[:-1]) if jumps(w)]	# in the order the jumps stand
    here = [(b, i) for b in blocks for i, (t, _) in enumerate(b.ins) if t.split()[0] in JUMPS]
    if len(slots) != len(here):
        raise Broken("%d jumps in the object, %d in the assembly" % (len(slots), len(here)))
    for (b, i), w in reversed(list(zip(here, slots))):
        if not b.ins[i][1]:
            continue
        if w == 0:
            b.ins.insert(i + 1, ("nop", False))
            moved = 1 if b.end and i < b.end[1] else 0
        else:
            if i == 0:
                raise Broken("%s: its jump's delay slot holds an instruction of another block" % b.name)
            b.ins[i - 1], b.ins[i] = b.ins[i], b.ins[i - 1]
            moved = -1 if b.end and i == b.end[1] else 0
        if moved:
            b.end = (b.end[0], b.end[1] + moved, b.end[2])


def code_id(blocks):
    """the compiled form's name: its instructions, block by block, whatever the compiler called its labels"""
    at = {l: b.name for b in blocks for l in b.labels}
    h = hashlib.sha256()
    for b in blocks:
        h.update(("%s\n" % b.name).encode())
        for t, _ in b.ins:
            h.update((re.sub(r"\$L\d+", lambda m: at[m[0]], t) + "\n").encode())
    return h.hexdigest()


def read_order(text):
    """-> (code id, [('at', (offset, what lies there)) | ('block', name)])"""
    code, seq = None, []
    for line in text.split("\n"):
        w = line.split("#")[0].split()
        if not w:
            continue
        if w[0] == "code":
            code = w[1]
        elif w[0] == "at":
            seq.append(("at", (int(w[1], 0), line.partition("#")[2].strip())))
        elif w[0].endswith(":"):
            for r in w[1:]:
                a, _, z = r.partition("-")
                seq += [("block", "%s.%d" % (w[0][:-1], k)) for k in range(int(a), int(z or a) + 1)]
        else:
            raise Broken("place.order: %s" % line)
    return code, seq


def successor(blocks, k):
    """the block that follows block k when it does not jump: its index, or None"""
    b = blocks[k]
    if b.end and b.end[0] != "branch":
        return None
    if k + 1 >= len(blocks) or blocks[k + 1].fn != b.fn:
        raise Broken("%s runs off its function's end" % b.name)
    return k + 1


def place(blocks, seq):
    """-> the lines of the code, and what it took: (jumps added, branches inverted, jumps dropped)"""
    index = {b.name: k for k, b in enumerate(blocks)}
    target = {l: k for k, b in enumerate(blocks) for l in b.labels}
    names = [n for t, n in seq if t == "block"]
    if sorted(names) != sorted(index):
        raise Broken("place.order does not name every block once")
    out, wanted, added, inverted, dropped = [], set(), 0, 0, 0
    body = []
    for i, (what, x) in enumerate(seq):
        if what == "at":
            body.append(("at", x))
            continue
        k = index[x]
        b, ins = blocks[k], [t for t, _ in blocks[k].ins]
        nxt = index[seq[i + 1][1]] if i + 1 < len(seq) and seq[i + 1][0] == "block" else None
        follow = successor(blocks, k)
        slot = b.end[1] + 1 if b.end else None
        if b.end and b.end[0] in ("branch", "jump") and b.end[2] in target:
            j, to = b.end[1], target[b.end[2]]
            op, _, args = ins[j].partition(" ")
            if b.end[0] == "jump" and to == nxt:
                ins = ins[:j] + [t for t in ins[slot:] if t != "nop"]	# it follows; the delay slot's instruction stays
                slot = None
                dropped += 1
            elif op in INVERSE and to == nxt and follow != nxt:
                ins[j] = "%s %s" % (INVERSE[op], ",".join(args.split(",")[:-1] + [blocks[follow].label]))
                wanted.add(follow)
                follow = nxt
                inverted += 1
            else:
                ins[j] = "%s %s" % (op, ",".join(args.split(",")[:-1] + [blocks[to].label]))
                wanted.add(to)
        slots = {q + 1 for q, t in enumerate(ins) if t.split()[0] in JUMPS}
        if follow is not None and follow != nxt:
            slots.add(len(ins) + 1)
            ins += ["b " + blocks[follow].label, "nop"]
            wanted.add(follow)
            added += 1
        body.append(("block", k, ins, slots))
    last = None
    for e in body:
        if e[0] == "at":
            offset, what = e[1]
            if offset < TEXT_AT or offset % 32:
                raise Broken("place.order: at 0x%x: not a cache line's start behind the header" % offset)
            out += ["", "/* from here, 0x%x in the image: %s */" % (offset, what)]
            if offset > TEXT_AT:
                out.append("\t.org\t0x%x" % (offset - TEXT_AT))
            last = None
            continue
        b = blocks[e[1]]
        if b.no == 0:
            out += ["", "\t.type\t%s, @function" % b.fn, "%s:" % b.fn]
        elif last != e[1] - 1:
            out += ["/* %s, block %d */" % (b.fn.split(".")[0], b.no)]
        if e[1] in wanted:
            out.append(b.label + ":")
        for q, t in enumerate(e[2]):
            op, _, args = t.partition(" ")
            out.append("\t%s%s%s" % (" " if q in e[3] else "", op, "\t" + args if args else ""))
        last = e[1]
    return out, (added, inverted, dropped)


HEAD = """/* SPDX-License-Identifier: GPL-2.0-only */
/* GENERATED: do not edit. The EEPROM engine as the build assembles it: sfp_i2c_tc.c, compiled, its basic blocks laid out by place.py in
 * the order of place.order (why: place.py's head). The source to read and to change is sfp_i2c_tc.c; after a change:
 *	build_engine.sh CC OBJCOPY OUTDIR place
 * compiler: %s
 * code: %s
 * %d blocks; %d jumps added, %d branches inverted, %d jumps dropped. A delay slot's instruction is set in by one space. */
	.text
	.balign	32
	.globl	engine_main
	.set	nomips16
	.set	nomicromips
	.set	noreorder"""


def main(a):
    if len(a) == 2 and a[0] == "--blocks":
        _, blocks, _ = parse(open(a[1]).read())
        for b in blocks:
            print("%-22s %3d %s" % (b.name, len(b.ins), " ".join((b.end[0], b.end[2])) if b.end else "-"))
        print("code", code_id(blocks))
        return 0
    if len(a) != 4 or a[0].startswith("-"):
        print(__doc__, file=sys.stderr)
        return 3
    data, blocks, compiler = parse(open(a[0]).read())
    code = code_id(blocks)
    want, seq = read_order(open(a[2]).read())
    if want != code:
        print("place.py: place.order is for another compiled form of the engine\n  this one:    %s\n  place.order: %s\n"
              "The source or the compiler has changed: the order must be found anew." % (code, want), file=sys.stderr)
        return 1
    fill_slots(blocks, open(a[1], "rb").read())
    lines, took = place(blocks, seq)
    with open(a[3], "w") as f:
        f.write("\n".join([HEAD % ((compiler, code, len(blocks)) + took)] + lines + [""] + data) + "\n")
    print("%s: %d blocks, %d jumps added, %d branches inverted, %d jumps dropped" % ((a[3], len(blocks)) + took))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except (Broken, OSError) as e:
        print("place.py: %s" % e, file=sys.stderr)
        sys.exit(2)
