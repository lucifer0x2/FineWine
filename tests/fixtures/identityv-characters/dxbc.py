"""Makes small compiled vertex shaders (DXBC) out of single instructions, for check-identityv-shaders.py."""
import struct

TEMP, INPUT, OUTPUT, NUMBERS, CONSTANT = 0, 1, 2, 4, 8


def operand(kind, *index, mask=None, select=None):
    """An index is a number, or a pair of a number and a (kind, register, component) that is added to it. `mask` marks a result."""
    form = mask << 4 if mask is not None else 2 << 2 | select << 4 if select is not None else 1 << 2 | 0xe4 << 4
    token, out = 2 | form | kind << 12 | len(index) << 20, []
    for place, value in enumerate(index):
        if isinstance(value, tuple):
            token |= 3 << (22+3*place)
            out += [value[0], *operand(value[1][0], value[1][1], select=value[1][2])]
        else:
            out.append(value)
    return [token, *out]


def magnitude(source):  # |x|
    return [source[0] | 1 << 31, 2 << 6 | 1, *source[1:]]


def instruction(code, *operands, more=()):
    words = sum(operands, []) + list(more)
    return [code | (len(words)+1) << 24, *words]


def buffer(slot, registers):
    return instruction(89, operand(CONSTANT, slot, registers))


def number(register, name=8):  # dcl_input_sgv vN.x, the number of the instance (8) or of the vertex (6)
    return instruction(96, operand(INPUT, register, mask=1), more=[name])


def move(to, source, mask=15):
    return instruction(54, operand(TEMP, to, mask=mask), source)


def dxbc(*code, stage=1):
    """Only the code. Names of inputs and outputs are DXMT's business."""
    words = [stage << 16 | 0x50, 2+sum(map(len, code)), *sum(code, [])]
    chunk = b"SHEX" + struct.pack(f"<I{len(words)}I", 4*len(words), *words)
    return b"DXBC" + bytes(16) + struct.pack("<4I", 1, 36+len(chunk), 1, 36) + chunk
