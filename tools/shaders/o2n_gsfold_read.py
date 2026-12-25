# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Reads the GLSL the translator wrote for a pass-through geometry shader and
finds its fold: the viewport mask and layer as expressions of constants and
uniform buffer words, the three input vertices emitted unchanged, at most an
"if the mask is not 0" around it. Anything outside that has no recipe.

A value is a tuple: ("const", word), ("load", bank, offset), (step, a, b),
("f2i", x), ("f2u", x), ("trunc", x), ("eq0"/"ne0", x), or ("input", what)
for a vertex's data, which may only be copied. Its type ("int", "uint",
"float", "bool") travels beside it as (value, type)."""
import re
import struct

# The steps of the stack code, by their numbers in the table (o2n_gsfold.py).
CONST, LOAD, ADD, SUB, MUL, SHL, SHR, SAR, AND, OR, XOR, F2I, F2U = range(1, 14)
FLAG_MASK, FLAG_LAYER, FLAG_RELATIVE = 1, 2, 4
# A recipe can load from the constant banks below this one.
GSFOLD_BANKS = 18
M32 = 0xFFFFFFFF

# Infix operators, loosest binding first, as in C.
LEVELS = (("|",), ("^",), ("&",), ("==", "!="), ("<<", ">>"), ("+", "-"), ("*", "/", "%"))
# ">>" is not here: its step depends on the sign of the type.
BINARY = {"+": ADD, "-": SUB, "*": MUL, "<<": SHL, "&": AND, "|": OR, "^": XOR}
FOLD = {
    ADD: lambda x, y: x + y,
    SUB: lambda x, y: x - y,
    MUL: lambda x, y: x * y,
    SHL: lambda x, y: x << y,
    SHR: lambda x, y: x >> y,
    SAR: lambda x, y: (x - (1 << 32) if x >> 31 else x) >> y,
    AND: lambda x, y: x & y,
    OR: lambda x, y: x | y,
    XOR: lambda x, y: x ^ y,
}
NEGATED = {"eq0": "ne0", "ne0": "eq0"}
COMPONENT = {"x": 0, "y": 1, "z": 2, "w": 3}
CASTS = ("floatBitsToInt", "floatBitsToUint", "intBitsToFloat", "uintBitsToFloat", "int", "uint",
         "trunc")
BUFFER = re.compile(r"gp_c(\d+)\Z")
OUTPUT = re.compile("out_attr[0-9]+")
COMMENT = re.compile(r"//[^\n]*|/\*.*?\*/", re.S)
# Hex, decimal float, exponent float, integer; a name; an operator.
TOKEN = re.compile(
    r"\s*(?:(0[xX][0-9a-fA-F]+[uU]?"
    r"|[0-9]+\.[0-9]*(?:[eE][-+]?[0-9]+)?[fF]?"
    r"|[0-9]+[eE][-+]?[0-9]+[fF]?"
    r"|[0-9]+[uU]?)"
    r"|([A-Za-z_][A-Za-z0-9_]*)"
    r"|(<<|>>|==|!=|<=|>=|&&|\|\||[-+*/%&|^~!<>=(){}\[\].,;?:]))")


class NoRecipe(Exception):
    """The geometry stage has to stay; the message is the reason."""


def const(value):
    return ("const", value & M32)


def is_const(value):
    return value[0] == "const"


def binary(step, a, b):
    """The step applied to a and b, worked out now when both are known."""
    if not (is_const(a) and is_const(b)):
        return (step, a, b)
    x, y = a[1], b[1]
    if y >= 32 and step in (SHL, SHR, SAR):
        raise NoRecipe("a shift by %d bits" % y)
    return const(FOLD[step](x, y))


def check_value(value, what):
    """Refuses a value that reads a vertex or leaves a trunc() hanging."""
    head = value[0]
    if head == "input":
        raise NoRecipe("the %s comes from a vertex (%s)" % (what, value[1]))
    if head == "trunc":
        raise NoRecipe("the %s has a trunc() that no int() or uint() follows" % what)
    for operand in value[1:]:
        if isinstance(operand, tuple):
            check_value(operand, what)


def tokens(text):
    text = COMMENT.sub(" ", text)
    found, at, end = [], 0, len(text.rstrip())
    while at < end:
        match = TOKEN.match(text, at)
        if match is None:
            rest = text[at:].lstrip()
            raise NoRecipe("text the reader does not know at %r" % rest[:20])
        found.append(match.group(match.lastindex))
        at = match.end()
    return found


def number(token):
    """(value, type) of a literal."""
    text = token.lower()
    kind = "uint" if text.endswith("u") else "int"
    if text.startswith("0x"):
        return const(int(text.rstrip("u"), 16)), kind
    if "." in text or "e" in text:
        bits = struct.pack("<f", float(text.rstrip("f")))
        return const(int.from_bytes(bits, "little")), "float"
    return const(int(text.rstrip("u"))), kind


def need_integer(kind, what):
    if kind not in ("int", "uint"):
        raise NoRecipe("%s of a %s" % (what, kind))


def combine(op, left, right):
    """left op right, both (value, type)."""
    a, kind = left
    b, other = right
    if op in ("==", "!="):
        # Only against 0, for the test of the mask.
        if b != const(0):
            raise NoRecipe("a comparison with something other than 0")
        return ("ne0" if op == "!=" else "eq0", a), "bool"
    need_integer(kind, op)
    need_integer(other, op)
    if op == ">>":
        return binary(SHR if kind == "uint" else SAR, a, b), kind
    if op != "<<" and kind != other:
        raise NoRecipe("%s between %s and %s" % (op, kind, other))
    return binary(BINARY[op], a, b), kind


def word_offset(row, column):
    """Byte offset of data[row][column]. The translator also writes word x as
    data[int(x >> 2)][int(x) & 3]."""
    base = binary(SHL, row, const(4))
    if is_const(column):
        if column[1] > 3:
            raise NoRecipe("component %d" % column[1])
        return binary(ADD, base, const(column[1] * 4))
    if column[0] != AND or column[2] != const(3):
        raise NoRecipe("a component picked by something other than '& 3'")
    word = column[1]
    if row[0] in (SHR, SAR) and row[1] == word and row[2] == const(2):
        return binary(SHL, word, const(2))
    return binary(ADD, base, binary(SHL, column, const(2)))


class Reader:
    """Walks main() keeping what every name holds; emits gets one record of
    mask, layer and copied outputs for each EmitVertex()."""

    def __init__(self, toks):
        self.toks = toks
        self.pos = 0
        self.declared = set()
        self.values = {}
        self.mask = self.layer = None
        self.copied = {}  # output component -> vertex it came from
        self.emits = []
        self.ended = False

    def peek(self):
        return self.toks[self.pos] if self.pos < len(self.toks) else None

    def take(self, want=None):
        token = self.peek()
        if token is None or want not in (None, token):
            raise NoRecipe("expected %r, found %r" % (want, token))
        self.pos += 1
        return token

    def skip(self, *wanted):
        for want in wanted:
            self.take(want)

    def accept(self, want):
        if self.peek() != want:
            return False
        self.pos += 1
        return True

    # Expressions.

    def expression(self, level=0):
        if level == len(LEVELS):
            return self.prefixed()
        left = self.expression(level + 1)
        while self.peek() in LEVELS[level]:
            op = self.take()
            if op in ("/", "%"):
                raise NoRecipe("a division")
            left = combine(op, left, self.expression(level + 1))
        return left

    def prefixed(self):
        if self.accept("-"):
            value, kind = self.prefixed()
            need_integer(kind, "negation")
            return binary(SUB, const(0), value), kind
        if self.accept("~"):
            value, kind = self.prefixed()
            need_integer(kind, "~")
            return binary(XOR, value, const(M32)), kind
        if not self.accept("!"):
            return self.primary()
        value, kind = self.prefixed()
        if kind != "bool":
            raise NoRecipe("! of a %s" % kind)
        if value[0] not in NEGATED:
            raise NoRecipe("! of a condition that is no comparison with 0 (%s)" % value[0])
        return (NEGATED[value[0]], value[1]), "bool"

    def primary(self):
        token = self.take()
        if token == "(":
            inner = self.expression()
            self.take(")")
            return inner
        if token[0].isdigit():
            return number(token)
        if self.peek() == "(":
            return self.call(token)
        buffer = BUFFER.match(token)
        if buffer:
            return self.uniform(int(buffer.group(1)))
        if token == "gl_ViewportMask":
            self.first_mask_word()
            if self.mask is None:
                raise NoRecipe("the mask is read before it is set")
            return self.mask
        if token == "gl_Layer":
            if self.layer is None:
                raise NoRecipe("the layer is read before it is set")
            return self.layer
        if token in self.values:
            return self.values[token]
        if token == "gl_in" or token.startswith("in_attr"):
            return self.vertex(token)
        raise NoRecipe("%s is read" % token)

    def first_mask_word(self):
        self.take("[")
        if self.take() != "0":
            raise NoRecipe("a word of the mask other than the first")
        self.take("]")

    def vertex(self, token):
        """gl_in[v].gl_Position.c or in_attrN[v].c."""
        self.take("[")
        index = self.take()
        self.skip("]", ".")
        name = self.take()
        if token != "gl_in":
            name = "%s.%s" % (token, name)
        elif name == "gl_Position":
            self.take(".")
            name += "." + self.take()
        else:
            raise NoRecipe("gl_in[].%s is read" % name)
        if not index.isdigit():
            raise NoRecipe("a vertex with a computed number")
        return ("input", "%s of vertex %s" % (name, index)), "float"

    def index(self):
        value, kind = self.expression()
        self.take("]")
        need_integer(kind, "an index")
        return value

    def uniform(self, bank):
        """gp_c<bank>.data[i].c or gp_c<bank>.data[i][j]."""
        if bank >= GSFOLD_BANKS:
            raise NoRecipe("constant bank %d, past the last one a recipe can load from" % bank)
        self.skip(".", "data", "[")
        row = self.index()
        if self.accept("."):
            letter = self.take()
            if letter not in COMPONENT:
                raise NoRecipe("component %s" % letter)
            offset = binary(ADD, binary(SHL, row, const(4)), const(4 * COMPONENT[letter]))
        else:
            self.take("[")
            offset = word_offset(row, self.index())
        check_value(offset, "uniform buffer offset")
        return ("load", bank, offset), "float"

    def call(self, name):
        if name not in CASTS:
            raise NoRecipe("a call of %s()" % name)
        self.take("(")
        arguments = [self.expression()]
        while self.accept(","):
            arguments.append(self.expression())
        self.take(")")
        if len(arguments) != 1:
            raise NoRecipe("%s() with %d arguments" % (name, len(arguments)))
        value, kind = arguments[0]
        if name.startswith("floatBitsTo"):
            if kind != "float":
                raise NoRecipe("%s() of a %s" % (name, kind))
            return value, "int" if name.endswith("Int") else "uint"
        if name.endswith("BitsToFloat"):
            need_integer(kind, name + "()")
            return value, "float"
        if name == "trunc":
            if kind != "float":
                raise NoRecipe("trunc() of a %s" % kind)
            return ("trunc", value), "float"
        if kind != "float":
            need_integer(kind, name + "()")
            return value, name
        if value[0] == "trunc":
            value = value[1]  # the conversion truncates anyway
        return ("f2i" if name == "int" else "f2u", value), name

    # Statements.

    def block(self, nested=False):
        while self.peek() not in (None, "}"):
            self.statement(nested)

    def statement(self, nested):
        token = self.peek()
        if self.ended and token != "return":
            raise NoRecipe("%s after EndPrimitive()" % token)
        if self.accept("precise"):
            token = self.peek()
        if token in ("float", "int", "uint", "bool"):
            self.take()
            self.declared.add(self.take())
            self.take(";")
        elif token == "return":
            self.skip("return", ";")
            if self.peek() not in (None, "}"):
                raise NoRecipe("code behind a return")
        elif token == "if":
            self.condition(nested)
        elif token in ("EmitVertex", "EndPrimitive"):
            self.skip(token, "(", ")", ";")
            if token == "EmitVertex":
                self.emit()
            else:
                self.ended = True
        else:
            self.assignment()

    def condition(self, nested):
        if nested:
            raise NoRecipe("an if inside an if")
        self.skip("if", "(")
        test, kind = self.expression()
        self.take(")")
        if (kind != "bool" or test[0] != "ne0" or self.mask is None
                or test[1] != self.mask[0]):
            raise NoRecipe("an if that asks for something other than a mask that is not 0")
        self.take("{")
        self.block(True)
        self.take("}")
        if self.peek() == "else":
            raise NoRecipe("an else")

    def assigned(self):
        self.take("=")
        return self.expression()

    def assignment(self):
        name = self.take()
        if name == "gl_ViewportMask":
            self.first_mask_word()
            self.mask = self.assigned()
            need_integer(self.mask[1], "the mask")
        elif name == "gl_Layer":
            self.layer = self.assigned()
            need_integer(self.layer[1], "the layer")
        elif name == "gl_Position" or OUTPUT.fullmatch(name):
            self.copy(name)
        elif name in self.declared:
            self.values[name] = self.assigned()
        else:
            raise NoRecipe("%s is set" % name)
        self.take(";")

    def copy(self, name):
        self.take(".")
        part = self.take()
        source = name if name == "gl_Position" else "in" + name[len("out"):]
        source = "%s.%s" % (source, part)
        value = self.assigned()[0]
        if value[0] != "input" or not value[1].startswith(source + " of vertex "):
            raise NoRecipe("%s.%s is not a copy of %s" % (name, part, source))
        self.copied["%s.%s" % (name, part)] = int(value[1].split()[-1])

    def emit(self):
        vertex = len(self.emits)
        if vertex > 2:
            raise NoRecipe("more than three vertices")
        if set(self.copied.values()) - {vertex}:
            raise NoRecipe("vertex %d copies another vertex's input" % vertex)
        if any("gl_Position." + c not in self.copied for c in "xyzw"):
            raise NoRecipe("vertex %d without its position" % vertex)
        self.emits.append((self.mask, self.layer, frozenset(self.copied)))
        self.copied = {}


def layout(pattern, text):
    return re.search(r"layout\s*\(\s*%s\s*;" % pattern, text) is not None


def recipe(glsl, meta=None):
    """(flags, mask value or None, layer value or None) of one translated
    geometry shader; `meta` is its .json. Raises NoRecipe."""
    if meta is not None:
        if not meta.get("gs_passthrough"):
            raise NoRecipe("it is no pass-through shader")
        if meta.get("gs_input") != "triangles":
            raise NoRecipe("it takes %s, not triangles" % meta.get("gs_input"))
    head, found, body = glsl.partition("void main()")
    if not found:
        raise NoRecipe("no main()")
    if not layout(r"invocations\s*=\s*1\s*,\s*triangles\s*\)\s*in\s*", head):
        raise NoRecipe("its input is not one invocation for each triangle")
    if not layout(r"triangle_strip\s*,\s*max_vertices\s*=\s*3\s*\)\s*out\s*", head):
        raise NoRecipe("its output is not a strip of three vertices")
    relative = layout(r"viewport_relative\s*\)\s*out\s+(?:highp\s+)?int\s+gl_Layer\s*", head)
    if meta is not None and relative != bool(meta.get("gs_viewport_relative")):
        raise NoRecipe("the GLSL and its notes disagree on viewport_relative")
    if re.search(r"\bgl_(?:ViewportIndex|PrimitiveID|InvocationID)\b", body):
        raise NoRecipe("it uses the primitive, invocation or viewport number")
    reader = Reader(tokens(body))
    reader.take("{")
    reader.block()
    reader.take("}")
    if reader.peek() is not None:
        raise NoRecipe("code behind main()")
    if len(reader.emits) != 3:
        raise NoRecipe("%d vertices" % len(reader.emits))
    if not reader.ended:
        raise NoRecipe("no EndPrimitive()")
    mask, layer, outputs = reader.emits[0]
    for other_mask, other_layer, other_outputs in reader.emits[1:]:
        if (other_mask, other_layer) != (mask, layer):
            raise NoRecipe("the mask or layer changes between vertices")
        if other_outputs != outputs:
            raise NoRecipe("not every vertex gets the same outputs")
    if mask is None and layer is None:
        raise NoRecipe("it sets neither mask nor layer")
    flags = FLAG_RELATIVE if relative else 0
    values = []
    for written, bit, what in ((mask, FLAG_MASK, "mask"), (layer, FLAG_LAYER, "layer")):
        if written is None:
            values.append(None)
            continue
        check_value(written[0], what)
        flags |= bit
        values.append(written[0])
    return flags, values[0], values[1]
