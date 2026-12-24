"""What the scene layer reads out of compiled vertex shaders (CharacterReader.hpp): bones, and whether a shader can bend a mesh at
all. Host only, no Wine, no GPU. The shaders are made of single instructions, see fixtures/identityv-characters/dxbc.py."""
import importlib.util
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
FIXTURE = Path(__file__).resolve().parent / "fixtures/identityv-characters"
spec = importlib.util.spec_from_file_location("dxbc", FIXTURE / "dxbc.py")
make = importlib.util.module_from_spec(spec)
spec.loader.exec_module(make)
TEMP, INPUT, OUTPUT, CONSTANT = make.TEMP, make.INPUT, make.OUTPUT, make.CONSTANT
operand, move, buffer, op = make.operand, make.move, make.buffer, make.instruction
POSITION = "=1"  # An output with the system value SV_Position, in register 0.
IF, ELSE, ENDIF, LOOP, ENDLOOP = (op(code) for code in (31, 18, 21, 48, 22))
ADD, DIV, DP4, MAD, MOVE, MUL = 0, 14, 17, 50, 54, 56
V0, V1, V2 = (operand(INPUT, i) for i in range(3))
IF_CONSTANT = op(31, operand(CONSTANT, 2, 0))


def bone(register, component=0, slot=2, kind=TEMP):
    return operand(CONSTANT, slot, (1, (kind, register, component)))


def C(register):
    return operand(CONSTANT, 2, register)


def read(register):
    return operand(TEMP, register)


def temp(register, mask=15):
    return operand(TEMP, register, mask=mask)


def result(register, mask=15):
    return operand(OUTPUT, register, mask=mask)


def limited(code, *operands):  # With _sat.
    first, *rest = op(code, *operands)
    return [first | 1 << 13, *rest]


class Shaders(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tools = tempfile.TemporaryDirectory()
        cls.program = Path(cls.tools.name) / "logic"
        subprocess.run(["/usr/bin/xcrun", "clang++", "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        "-I", ROOT / "scripts/identityv/render", FIXTURE / "logic.cpp", "-o", cls.program], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tools.cleanup()

    def run_logic(self, *arguments):
        return subprocess.run([self.program, *map(str, arguments)], check=True, capture_output=True, text=True).stdout.strip()

    def shader(self, *code, names=(POSITION,), stage=1):
        path = Path(self.tools.name) / "shader.bin"
        path.write_bytes(make.dxbc(*code, stage=stage))
        return dict(p.split("=") for p in self.run_logic("shader", path, *names).split())

    def test_bones_by_name(self):
        self.assertEqual(self.shader(names=[POSITION, "BLENDINDICES"])["candidate"], "1")
        self.assertEqual(self.shader(names=[POSITION, "blendweight0"])["named"], "1")
        self.assertEqual(self.shader(names=[POSITION, "TEXCOORD"])["candidate"], "0")
        self.assertEqual(self.shader(names=[POSITION, "BLENDINDICES-"])["named"], "0", "an input that nobody reads")

    def test_index_from_the_vertex(self):
        found = self.shader(buffer(2, 96), move(0, operand(INPUT, 1)), move(1, bone(0)))
        self.assertEqual((found["indexed"], found["slots"], found["size2"], found["candidate"]), ("1", "4", "96", "1"))
        self.assertEqual(self.shader(move(1, bone(1, kind=INPUT)))["indexed"], "1", "without a register between")

    def test_index_from_the_instance(self):
        code = make.number(2), move(0, operand(INPUT, 2)), move(1, bone(0))
        self.assertEqual(self.shader(*code)["indexed"], "0")
        self.assertEqual(self.shader(*code[1:])["indexed"], "1")
        self.assertEqual(self.shader(make.number(2, name=6), *code[1:])["indexed"], "1", "the number of the vertex")

    def test_a_register_that_is_used_again(self):
        first, again = move(0, operand(INPUT, 1)), move(0, operand(CONSTANT, 0, 3))
        self.assertEqual(self.shader(first, again, move(1, bone(0)))["indexed"], "0")
        self.assertEqual(self.shader(first, move(0, operand(CONSTANT, 0, 3), mask=14), move(1, bone(0)))["indexed"], "1", "x still comes from the vertex")

    def test_a_register_that_may_have_been_used_again(self):
        first, again = move(0, operand(INPUT, 1)), move(0, operand(CONSTANT, 0, 3))
        self.assertEqual(self.shader(first, IF, again, ENDIF, move(1, bone(0)))["indexed"], "1", "the branch may not be taken")
        self.assertEqual(self.shader(LOOP, move(1, bone(0)), first, ENDLOOP)["indexed"], "1", "the second time round")
        self.assertEqual(self.shader(again, LOOP, move(1, bone(0)), first, ENDLOOP)["indexed"], "1", "the second time round, although it was set before")
        self.assertEqual(self.shader(LOOP, move(1, bone(0)), again, ENDLOOP)["indexed"], "0")
        chain = move(1, bone(0)), move(0, operand(TEMP, 2)), move(2, operand(TEMP, 3)), move(3, operand(INPUT, 1))
        self.assertEqual(self.shader(LOOP, *chain, ENDLOOP)["indexed"], "1", "only the fourth time round")

    def test_fixed_constants(self):
        self.assertEqual(self.shader(move(0, operand(CONSTANT, 2, 5)))["indexed"], "0")

    def rigid(self, *code, names=(POSITION, "POSITION@0", "TEXCOORD@1", "NORMAL@2"), **how):
        """A shader that writes o0 as SV_Position. v0 is the position of the vertex, v1 and v2 are other inputs."""
        return self.shader(*code, names=names, **how)["rigid"]

    def test_what_cannot_bend(self):
        matrix = [op(DP4, result(0, 1 << i), V0, C(i)) for i in range(4)]
        self.assertEqual(self.rigid(*matrix), "1", "one matrix")
        self.assertEqual(self.rigid(op(MUL, temp(0), V0, C(0)), op(MAD, temp(0), read(0), C(1), C(2)), op(DIV, temp(0), read(0), C(3)), op(ADD, result(0), read(0), V0)), "1", "sums and products")
        self.assertEqual(self.rigid(op(56, temp(0), V1, V2), op(MOVE, result(1), read(0)), *matrix), "1", "what goes to another output")
        self.assertEqual(self.rigid(make.number(1), move(0, V1), op(MOVE, temp(1), bone(0)), op(DP4, result(0), V0, read(1))), "1", "one place for each instance")
        self.assertEqual(self.rigid(IF_CONSTANT, *matrix, ELSE, op(MOVE, result(0), V0), ENDIF), "1", "the same branch for all")
        self.assertEqual(self.rigid(op(43, temp(0), V0), op(DP4, result(0), read(0), C(0))), "1", "a position in whole numbers")

    def test_what_may_bend(self):
        matrix = [op(DP4, result(0, 1 << i), V0, C(i)) for i in range(4)]
        for name, code in {
            "a branch by the vertex, and a matrix by that": (make.instruction(31, V0), op(MOVE, temp(0), C(0)), ELSE, op(MOVE, temp(0), C(1)), ENDIF, op(MOVE, temp(1), bone(0)), op(MOVE, result(0), read(1))),
            "a blend of two matrices by a texture coordinate": (op(DP4, temp(0), V0, C(0)), op(DP4, temp(1), V0, C(4)), op(MUL, temp(0), read(0), V1), op(MAD, result(0), read(1), V1, read(0))),
            "a blend of two matrices by the position itself": (op(DP4, temp(0), V0, C(0)), op(MUL, result(0), read(0), V0)),
            "an offset along the normal": (op(MAD, temp(0), V2, C(9), V0), op(DP4, result(0), read(0), C(0))),
            "a wave": (op(77, temp(1), temp(2), V0), op(MAD, result(0), read(1), C(0), V0)),
            "the other half of a wave": (op(77, temp(1), temp(2), V0), op(MAD, result(0), read(2), C(0), V0)),
            "a larger one of two": (op(52, result(0), V0, C(0)),),
            "a position that is cut to 0 to 1": (limited(MOVE, result(0), V0),),
            "a position without its sign": (op(MOVE, result(0), make.magnitude(V0)),),
            "a product with itself": (op(MUL, result(0), V0, V0),),
            "a quotient by itself": (op(DIV, result(0), C(0), V0),),
            "a select by the vertex": (op(55, temp(0), V1, C(0), C(1)), *matrix),
            "a matrix by an input": (op(MOVE, temp(1), bone(1, kind=INPUT)), op(DP4, result(0), V0, read(1))),
            "a color out of a table in the code": (op(MOVE, temp(5), operand(9, (0, (INPUT, 1, 0)))), *matrix),
            "an array of registers": (op(MOVE, operand(3, 0, 0, mask=15), C(0)), op(MOVE, result(0), operand(3, 0, 0))),
            "an output by an index": (move(0, V1), op(MOVE, operand(OUTPUT, (0, (TEMP, 0, 0)), mask=15), C(0))),
            "an output by the number of the instance": (make.number(3), move(0, operand(INPUT, 3)), *matrix, op(MOVE, operand(OUTPUT, (1, (TEMP, 0, 0)), mask=15), V1)),
            "a loop that carries it": (LOOP, op(MOVE, temp(0), read(1)), op(MOVE, temp(1), read(2)), op(MOVE, temp(2), V1), ENDLOOP, op(ADD, result(0), V0, read(0))),
            "a loop that ends by the vertex": (LOOP, make.instruction(3, V1), ENDLOOP, *matrix),
            "functions of its own": (make.instruction(44), *matrix),
        }.items():
            self.assertEqual(self.rigid(*code), "0", name)
        for name in ("BLENDINDICES@3", "srv", "uav"):
            self.assertEqual(self.rigid(*matrix, names=(POSITION, "POSITION@0", name)), "0", name)
        self.assertEqual(self.rigid(*matrix, names=(POSITION, "TEXCOORD@0")), "0", "no input is called POSITION")
        self.assertEqual(self.rigid(*matrix, names=(POSITION, "POSITION@0", "COLOR@0")), "0", "two names in one register")
        self.assertEqual(self.rigid(*matrix, names=("POSITION@0",)), "0", "no position comes out")
        self.assertEqual(self.rigid(*matrix, names=("=1@1", "POSITION@0"), stage=0), "0", "a pixel shader")

    def test_which_buffer_holds_the_bones(self):
        first, second = (op(MOVE, temp(1), bone(1, slot=slot, kind=INPUT)) for slot in (0, 3))
        self.assertEqual(self.shader(second)["bones"], "3")
        self.assertEqual(self.shader(first, second)["bones"], "-1", "one of them may be a table that all share")
        self.assertEqual(self.shader(second, names=[POSITION, "srv"])["bones"], "-1", "they may be in a texture")
        self.assertEqual(self.shader(move(0, V1))["bones"], "-1")

    def test_other_stages_and_no_position(self):
        self.assertEqual(self.shader(move(1, bone(1, kind=INPUT)), names=[POSITION, "BLENDINDICES"], stage=0)["candidate"], "0")
        self.assertEqual(self.shader(names=["BLENDINDICES"])["candidate"], "0")

    def test_shaders_nobody_may_repeat(self):
        for name, why in ((POSITION, "0"), ("=2", "6"), ("=3", "6"), ("uav", "7")):
            self.assertEqual(self.shader(names=[POSITION, "BLENDINDICES", name])["refused"], why, name)

    def test_broken_shaders(self):
        whole = make.dxbc(buffer(2, 96), LOOP, move(1, bone(1, kind=INPUT)), ENDLOOP)
        path = Path(self.tools.name) / "broken.bin"
        for size in range(0, len(whole)):
            path.write_bytes(whole[:size])
            self.assertIn("vertex=0", self.run_logic("shader", path, POSITION))


if __name__ == "__main__":
    unittest.main()
