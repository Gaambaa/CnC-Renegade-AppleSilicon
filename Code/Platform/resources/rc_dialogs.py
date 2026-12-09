#!/usr/bin/env python3
"""Compile the DIALOG resources of a Win32 .rc script into C++ data.

Outside Windows there is no resource section, but WWUi builds every menu and dialog by
reading DLGTEMPLATE resources (WWUi/dialogparser.cpp). This tool does the part of rc.exe the
game needs: it turns each DIALOG statement into the same binary DLGTEMPLATE that rc.exe
writes (little-endian 16/32-bit fields, UTF-16 strings, DWORD-aligned items) and emits a C++
file that registers the blobs with the win32 shim, where FindResource/LoadResource find them.

Usage: rc_dialogs.py <input.rc> <output.cpp> [--define NAME]...

Supported: DIALOG (not DIALOGEX) with STYLE, EXSTYLE, CAPTION, FONT, CLASS and MENU, and the
controls CONTROL, LTEXT, RTEXT, CTEXT, PUSHBUTTON, DEFPUSHBUTTON, EDITTEXT, COMBOBOX,
LISTBOX, GROUPBOX, CHECKBOX, AUTOCHECKBOX, RADIOBUTTON, AUTORADIOBUTTON, SCROLLBAR and ICON.
Symbols come from the #define lines of the files the script #includes. Anything unknown is
an error, so a dialog can never be built from a silently wrong template.
"""

import argparse
import os
import re
import struct
import sys

# Win32 values (winuser.h / commctrl.h). rc.exe resolves these from the SDK headers.
WIN32_CONSTANTS = {
    # window styles
    "WS_OVERLAPPED": 0x00000000, "WS_POPUP": 0x80000000, "WS_CHILD": 0x40000000,
    "WS_MINIMIZE": 0x20000000, "WS_VISIBLE": 0x10000000, "WS_DISABLED": 0x08000000,
    "WS_CLIPSIBLINGS": 0x04000000, "WS_CLIPCHILDREN": 0x02000000, "WS_MAXIMIZE": 0x01000000,
    "WS_CAPTION": 0x00C00000, "WS_BORDER": 0x00800000, "WS_DLGFRAME": 0x00400000,
    "WS_VSCROLL": 0x00200000, "WS_HSCROLL": 0x00100000, "WS_SYSMENU": 0x00080000,
    "WS_THICKFRAME": 0x00040000, "WS_GROUP": 0x00020000, "WS_TABSTOP": 0x00010000,
    "WS_MINIMIZEBOX": 0x00020000, "WS_MAXIMIZEBOX": 0x00010000,
    # extended window styles
    "WS_EX_DLGMODALFRAME": 0x00000001, "WS_EX_NOPARENTNOTIFY": 0x00000004,
    "WS_EX_TOPMOST": 0x00000008, "WS_EX_ACCEPTFILES": 0x00000010,
    "WS_EX_TRANSPARENT": 0x00000020, "WS_EX_TOOLWINDOW": 0x00000080,
    "WS_EX_WINDOWEDGE": 0x00000100, "WS_EX_CLIENTEDGE": 0x00000200,
    "WS_EX_CONTEXTHELP": 0x00000400, "WS_EX_RIGHT": 0x00001000,
    "WS_EX_STATICEDGE": 0x00020000,
    # dialog styles
    "DS_ABSALIGN": 0x01, "DS_SYSMODAL": 0x02, "DS_LOCALEDIT": 0x20, "DS_SETFONT": 0x40,
    "DS_MODALFRAME": 0x80, "DS_NOIDLEMSG": 0x100, "DS_SETFOREGROUND": 0x200,
    "DS_3DLOOK": 0x0004, "DS_FIXEDSYS": 0x0008, "DS_NOFAILCREATE": 0x0010,
    "DS_CONTROL": 0x0400, "DS_CENTER": 0x0800, "DS_CENTERMOUSE": 0x1000,
    "DS_CONTEXTHELP": 0x2000,
    # static
    "SS_LEFT": 0x00, "SS_CENTER": 0x01, "SS_RIGHT": 0x02, "SS_ICON": 0x03,
    "SS_BLACKRECT": 0x04, "SS_GRAYRECT": 0x05, "SS_WHITERECT": 0x06, "SS_BLACKFRAME": 0x07,
    "SS_GRAYFRAME": 0x08, "SS_WHITEFRAME": 0x09, "SS_USERITEM": 0x0A, "SS_SIMPLE": 0x0B,
    "SS_LEFTNOWORDWRAP": 0x0C, "SS_OWNERDRAW": 0x0D, "SS_BITMAP": 0x0E,
    "SS_ENHMETAFILE": 0x0F, "SS_ETCHEDHORZ": 0x10, "SS_ETCHEDVERT": 0x11,
    "SS_ETCHEDFRAME": 0x12, "SS_NOPREFIX": 0x80, "SS_NOTIFY": 0x100,
    "SS_CENTERIMAGE": 0x200, "SS_RIGHTJUST": 0x400, "SS_REALSIZEIMAGE": 0x800,
    "SS_SUNKEN": 0x1000,
    # button
    "BS_PUSHBUTTON": 0x00, "BS_DEFPUSHBUTTON": 0x01, "BS_CHECKBOX": 0x02,
    "BS_AUTOCHECKBOX": 0x03, "BS_RADIOBUTTON": 0x04, "BS_3STATE": 0x05,
    "BS_AUTO3STATE": 0x06, "BS_GROUPBOX": 0x07, "BS_USERBUTTON": 0x08,
    "BS_AUTORADIOBUTTON": 0x09, "BS_OWNERDRAW": 0x0B, "BS_LEFTTEXT": 0x20,
    "BS_TEXT": 0x00, "BS_ICON": 0x40, "BS_BITMAP": 0x80, "BS_LEFT": 0x100,
    "BS_RIGHT": 0x200, "BS_CENTER": 0x300, "BS_TOP": 0x400, "BS_BOTTOM": 0x800,
    "BS_VCENTER": 0xC00, "BS_PUSHLIKE": 0x1000, "BS_MULTILINE": 0x2000,
    "BS_NOTIFY": 0x4000, "BS_FLAT": 0x8000,
    # edit
    "ES_LEFT": 0x00, "ES_CENTER": 0x01, "ES_RIGHT": 0x02, "ES_MULTILINE": 0x04,
    "ES_UPPERCASE": 0x08, "ES_LOWERCASE": 0x10, "ES_PASSWORD": 0x20,
    "ES_AUTOVSCROLL": 0x40, "ES_AUTOHSCROLL": 0x80, "ES_NOHIDESEL": 0x100,
    "ES_OEMCONVERT": 0x400, "ES_READONLY": 0x800, "ES_WANTRETURN": 0x1000,
    "ES_NUMBER": 0x2000,
    # combo box
    "CBS_SIMPLE": 0x01, "CBS_DROPDOWN": 0x02, "CBS_DROPDOWNLIST": 0x03,
    "CBS_OWNERDRAWFIXED": 0x10, "CBS_OWNERDRAWVARIABLE": 0x20, "CBS_AUTOHSCROLL": 0x40,
    "CBS_OEMCONVERT": 0x80, "CBS_SORT": 0x100, "CBS_HASSTRINGS": 0x200,
    "CBS_NOINTEGRALHEIGHT": 0x400, "CBS_DISABLENOSCROLL": 0x800, "CBS_UPPERCASE": 0x2000,
    "CBS_LOWERCASE": 0x4000,
    # list box
    "LBS_NOTIFY": 0x01, "LBS_SORT": 0x02, "LBS_NOREDRAW": 0x04, "LBS_MULTIPLESEL": 0x08,
    "LBS_OWNERDRAWFIXED": 0x10, "LBS_OWNERDRAWVARIABLE": 0x20, "LBS_HASSTRINGS": 0x40,
    "LBS_USETABSTOPS": 0x80, "LBS_NOINTEGRALHEIGHT": 0x100, "LBS_MULTICOLUMN": 0x200,
    "LBS_WANTKEYBOARDINPUT": 0x400, "LBS_EXTENDEDSEL": 0x800,
    "LBS_DISABLENOSCROLL": 0x1000, "LBS_NODATA": 0x2000, "LBS_NOSEL": 0x4000,
    # scroll bar
    "SBS_HORZ": 0x00, "SBS_VERT": 0x01,
    # list view
    "LVS_ICON": 0x0000, "LVS_REPORT": 0x0001, "LVS_SMALLICON": 0x0002, "LVS_LIST": 0x0003,
    "LVS_SINGLESEL": 0x0004, "LVS_SHOWSELALWAYS": 0x0008, "LVS_SORTASCENDING": 0x0010,
    "LVS_SORTDESCENDING": 0x0020, "LVS_SHAREIMAGELISTS": 0x0040, "LVS_NOLABELWRAP": 0x0080,
    "LVS_AUTOARRANGE": 0x0100, "LVS_EDITLABELS": 0x0200, "LVS_OWNERDATA": 0x1000,
    "LVS_NOSCROLL": 0x2000, "LVS_ALIGNLEFT": 0x0800, "LVS_OWNERDRAWFIXED": 0x0400,
    "LVS_NOCOLUMNHEADER": 0x4000, "LVS_NOSORTHEADER": 0x8000,
    # track bar
    "TBS_AUTOTICKS": 0x0001, "TBS_VERT": 0x0002, "TBS_HORZ": 0x0000, "TBS_TOP": 0x0004,
    "TBS_BOTTOM": 0x0000, "TBS_LEFT": 0x0004, "TBS_RIGHT": 0x0000, "TBS_BOTH": 0x0008,
    "TBS_NOTICKS": 0x0010, "TBS_ENABLESELRANGE": 0x0020, "TBS_FIXEDLENGTH": 0x0040,
    "TBS_NOTHUMB": 0x0080, "TBS_TOOLTIPS": 0x0100,
    # progress bar
    "PBS_SMOOTH": 0x01, "PBS_VERTICAL": 0x04,
    # tab control
    "TCS_TABS": 0x0000, "TCS_BUTTONS": 0x0100, "TCS_MULTILINE": 0x0200,
    "TCS_FIXEDWIDTH": 0x0400, "TCS_FOCUSNEVER": 0x8000,
    # tree view
    "TVS_HASBUTTONS": 0x0001, "TVS_HASLINES": 0x0002, "TVS_LINESATROOT": 0x0004,
    "TVS_EDITLABELS": 0x0008, "TVS_DISABLEDRAGDROP": 0x0010, "TVS_SHOWSELALWAYS": 0x0020,
    # afxres.h
    "IDC_STATIC": -1,
    "IDOK": 1, "IDCANCEL": 2, "IDABORT": 3, "IDRETRY": 4, "IDIGNORE": 5, "IDYES": 6,
    "IDNO": 7, "IDCLOSE": 8, "IDHELP": 9,
}

# Predefined window classes and their DLGTEMPLATE ordinals.
CLASS_ORDINALS = {"BUTTON": 0x80, "EDIT": 0x81, "STATIC": 0x82, "LISTBOX": 0x83,
                  "SCROLLBAR": 0x84, "COMBOBOX": 0x85}

CHILD = WIN32_CONSTANTS["WS_CHILD"] | WIN32_CONSTANTS["WS_VISIBLE"]
C = WIN32_CONSTANTS

# keyword: (class ordinal, default style, has text)
CONTROL_KEYWORDS = {
    "LTEXT": (0x82, C["SS_LEFT"] | C["WS_GROUP"], True),
    "RTEXT": (0x82, C["SS_RIGHT"] | C["WS_GROUP"], True),
    "CTEXT": (0x82, C["SS_CENTER"] | C["WS_GROUP"], True),
    "ICON": (0x82, C["SS_ICON"], True),
    "PUSHBUTTON": (0x80, C["BS_PUSHBUTTON"] | C["WS_TABSTOP"], True),
    "DEFPUSHBUTTON": (0x80, C["BS_DEFPUSHBUTTON"] | C["WS_TABSTOP"], True),
    "CHECKBOX": (0x80, C["BS_CHECKBOX"] | C["WS_TABSTOP"], True),
    "AUTOCHECKBOX": (0x80, C["BS_AUTOCHECKBOX"] | C["WS_TABSTOP"], True),
    "RADIOBUTTON": (0x80, C["BS_RADIOBUTTON"], True),
    "AUTORADIOBUTTON": (0x80, C["BS_AUTORADIOBUTTON"], True),
    "GROUPBOX": (0x80, C["BS_GROUPBOX"], True),
    "EDITTEXT": (0x81, C["ES_LEFT"] | C["WS_BORDER"] | C["WS_TABSTOP"], False),
    "COMBOBOX": (0x85, C["CBS_SIMPLE"] | C["WS_TABSTOP"], False),
    "LISTBOX": (0x83, C["LBS_NOTIFY"] | C["WS_BORDER"], False),
    "SCROLLBAR": (0x84, C["SBS_HORZ"], False),
}
ALL_CONTROL_KEYWORDS = set(CONTROL_KEYWORDS) | {"CONTROL"}
DIALOG_OPTIONS = {"STYLE", "EXSTYLE", "CAPTION", "FONT", "CLASS", "MENU", "LANGUAGE", "BEGIN",
                  "CHARACTERISTICS", "VERSION"}
STATEMENT_STARTS = ALL_CONTROL_KEYWORDS | DIALOG_OPTIONS | {"END"}
MEMORY_OPTIONS = {"DISCARDABLE", "MOVEABLE", "FIXED", "PURE", "IMPURE", "PRELOAD", "LOADONCALL"}


class RcError(Exception):
    pass


# ---------------------------------------------------------------------------------------------
# Preprocessing: #include (for #define symbols), #define, and #if/#ifdef/#ifndef/#else/#endif.
# ---------------------------------------------------------------------------------------------

def read_text(path):
    with open(path, "rb") as f:
        data = f.read()
    return data.decode("cp1252")  # the scripts are Windows-1252 (e.g. the copyright sign)


def eval_condition(expr, defines):
    expr = expr.split("//")[0].strip()
    expr = re.sub(r"defined\s*\(\s*(\w+)\s*\)", lambda m: "1" if m.group(1) in defines else "0", expr)
    expr = re.sub(r"defined\s+(\w+)", lambda m: "1" if m.group(1) in defines else "0", expr)
    expr = expr.replace("||", " or ").replace("&&", " and ")
    expr = re.sub(r"!(?!=)", " not ", expr)
    expr = re.sub(r"\b[A-Za-z_]\w*\b",
                  lambda m: m.group(0) if m.group(0) in ("and", "or", "not") else
                  str(defines.get(m.group(0), 0) or 0), expr)
    return bool(eval(expr, {"__builtins__": {}}))


def preprocess(path, defines, symbols, include_dirs, seen=None):
    """Returns the active lines of path; collects #define symbols from it and its includes."""
    seen = seen if seen is not None else set()
    out = []
    stack = []  # (active, taken)
    active = True
    for raw in read_text(path).splitlines():
        line = raw.strip()
        m = re.match(r"#\s*(\w+)\s*(.*)", line)
        if m:
            directive, rest = m.group(1), m.group(2)
            if directive in ("if", "ifdef", "ifndef"):
                if directive == "ifdef":
                    cond = rest.split()[0] in defines
                elif directive == "ifndef":
                    cond = rest.split()[0] not in defines
                else:
                    cond = eval_condition(rest, defines)
                stack.append((active, cond and active))
                active = active and cond
            elif directive == "elif":
                parent, taken = stack[-1]
                cond = parent and not taken and eval_condition(rest, defines)
                stack[-1] = (parent, taken or cond)
                active = cond
            elif directive == "else":
                parent, taken = stack[-1]
                active = parent and not taken
                stack[-1] = (parent, True)
            elif directive == "endif":
                active, _ = stack.pop()
            elif not active:
                pass
            elif directive == "include":
                name = rest.strip().strip('"<>')
                for d in [os.path.dirname(path)] + include_dirs:
                    candidate = os.path.join(d, name)
                    if os.path.exists(candidate):
                        if candidate not in seen:
                            seen.add(candidate)
                            preprocess(candidate, defines, symbols, include_dirs, seen)
                        break
                # Missing SDK/MFC headers (afxres.h, windows.h) are covered by WIN32_CONSTANTS.
            elif directive == "define":
                dm = re.match(r"(\w+)\s*(.*)", rest)
                if dm:
                    value = dm.group(2).split("//")[0].strip()
                    defines[dm.group(1)] = value or "1"
                    symbols[dm.group(1)] = value
            continue
        if active:
            out.append(raw)
    if stack:
        raise RcError("%s: unterminated #if" % path)
    return out


# ---------------------------------------------------------------------------------------------
# Tokenizer and expression evaluation
# ---------------------------------------------------------------------------------------------

TOKEN_RE = re.compile(r'\s*(?:(?P<str>L?"(?:[^"]|"")*")|(?P<num>-?(?:0[xX][0-9a-fA-F]+|\d+)[lLuU]*)'
                      r'|(?P<id>[A-Za-z_]\w*)|(?P<op>[,|+\-()~]))')


def tokenize(text):
    tokens = []
    pos = 0
    text = re.sub(r"//[^\n]*", "", text)
    while pos < len(text):
        if text[pos:].strip() == "":
            break
        m = TOKEN_RE.match(text, pos)
        if not m:
            raise RcError("cannot tokenize near: %r" % text[pos:pos + 40])
        pos = m.end()
        kind = m.lastgroup
        tokens.append((kind, m.group(kind)))
    return tokens


def unquote(token):
    s = token[1:] if token.startswith("L") else token
    s = s[1:-1].replace('""', '"')
    escapes = {"n": "\n", "t": "\t", "r": "\r", "\\": "\\", '"': '"', "0": "\0", "a": "\a"}
    return re.sub(r"\\(.)", lambda m: escapes.get(m.group(1), m.group(0)), s)


class Resolver:
    def __init__(self, symbols):
        self.symbols = symbols
        self.cache = {}

    def value(self, name, depth=0):
        if name in WIN32_CONSTANTS:
            return WIN32_CONSTANTS[name]
        if name in self.cache:
            return self.cache[name]
        if name in self.symbols and depth < 500:
            text = self.symbols[name].strip()
            value = self.evaluate(tokenize(text), depth + 1)
            self.cache[name] = value
            return value
        raise RcError("unknown symbol %s" % name)

    def evaluate(self, tokens, depth=0):
        """Evaluates a token list joined by |, +, -, NOT, ~ into an int."""
        value = 0
        i = 0
        op = "|"
        while i < len(tokens):
            kind, text = tokens[i]
            negate = False
            if kind == "op" and text in "|+-":
                op = text
                i += 1
                continue
            if kind == "id" and text == "NOT":
                op = "NOT"
                i += 1
                continue
            if kind == "op" and text == "~":
                negate = True
                i += 1
                kind, text = tokens[i]
            if kind == "op" and text == "(":
                level, j = 1, i + 1
                while level:
                    level += {"(": 1, ")": -1}.get(tokens[j][1], 0) if tokens[j][0] == "op" else 0
                    j += 1
                term = self.evaluate(tokens[i + 1:j - 1], depth)
                i = j
            else:
                if kind == "num":
                    term = int(text.rstrip("lLuU"), 0)
                elif kind == "id":
                    term = self.value(text, depth)
                else:
                    raise RcError("unexpected %r in expression" % text)
                i += 1
            if negate:
                term = ~term
            if op == "|":
                value |= term
            elif op == "+":
                value += term
            elif op == "-":
                value -= term
            elif op == "NOT":
                value &= ~term
            op = "|"
        return value


# ---------------------------------------------------------------------------------------------
# DIALOG parsing
# ---------------------------------------------------------------------------------------------

class Parser:
    def __init__(self, tokens, resolver):
        self.t = tokens
        self.i = 0
        self.r = resolver

    def peek(self, k=0):
        return self.t[self.i + k] if self.i + k < len(self.t) else (None, None)

    def next(self):
        tok = self.peek()
        self.i += 1
        return tok

    def expect(self, text):
        kind, value = self.next()
        if value != text:
            raise RcError("expected %s, got %r" % (text, value))

    def expression(self):
        """Tokens up to the next comma (or the end of the statement), evaluated."""
        start = self.i
        level = 0
        while self.i < len(self.t):
            kind, value = self.t[self.i]
            if kind == "op" and value == "(":
                level += 1
            elif kind == "op" and value == ")":
                level -= 1
            elif level == 0 and kind == "op" and value == ",":
                break
            elif level == 0 and kind == "id" and value in STATEMENT_STARTS \
                    and self.i > start and self.t[self.i - 1][1] not in ("|", "NOT", "+", "-", "~"):
                break
            elif level == 0 and kind == "str" and self.i > start:
                break
            self.i += 1
        if self.i == start:
            raise RcError("missing value near token %d" % start)
        return self.r.evaluate(self.t[start:self.i])

    def style_expression(self, base):
        """A style expression applied on top of default bits: "A | B" adds, "NOT A" removes."""
        start = self.i
        self.expression()
        return self.r.evaluate([("num", str(base))] + self.t[start:self.i]) & 0xFFFFFFFF

    def comma(self):
        if self.peek()[1] == ",":
            self.i += 1
            return True
        return False

    def text_or_id(self):
        kind, value = self.peek()
        if kind == "str":
            self.i += 1
            return unquote(value)
        return self.expression()

    def control(self):
        _, keyword = self.next()
        item = {"exstyle": 0}
        if keyword == "CONTROL":
            item["text"] = self.text_or_id(); self.comma()
            item["id"] = self.expression(); self.comma()
            kind, cls = self.next()
            if kind != "str":
                raise RcError("CONTROL class must be a string, got %r" % cls)
            cls = unquote(cls)
            item["class"] = CLASS_ORDINALS.get(cls.upper(), cls)
            self.comma()
            item["style"] = self.style_expression(CHILD); self.comma()
            x = self.expression(); self.comma()
            y = self.expression(); self.comma()
            cx = self.expression(); self.comma()
            cy = self.expression()
            if self.comma():
                item["exstyle"] = self.expression()
        else:
            if keyword not in CONTROL_KEYWORDS:
                raise RcError("unsupported dialog statement %s" % keyword)
            cls, default_style, has_text = CONTROL_KEYWORDS[keyword]
            item["class"] = cls
            item["text"] = ""
            if has_text:
                item["text"] = self.text_or_id(); self.comma()
            item["id"] = self.expression(); self.comma()
            x = self.expression(); self.comma()
            y = self.expression(); self.comma()
            cx = self.expression(); self.comma()
            cy = self.expression()
            style = CHILD | default_style
            if self.comma():
                if keyword == "COMBOBOX":
                    # rc.exe applies CBS_SIMPLE only when no style is given (it would otherwise
                    # turn CBS_DROPDOWN into CBS_DROPDOWNLIST).
                    style &= ~C["CBS_SIMPLE"]
                style = self.style_expression(style)
                if self.comma():
                    item["exstyle"] = self.expression()
            item["style"] = style
        item["rect"] = (x, y, cx, cy)
        return item

    def dialog(self, name_tokens):
        while self.peek()[1] in MEMORY_OPTIONS:
            self.i += 1
        x = self.expression(); self.comma()
        y = self.expression(); self.comma()
        cx = self.expression(); self.comma()
        cy = self.expression()
        dlg = {"rect": (x, y, cx, cy),
               "style": C["WS_POPUP"] | C["WS_BORDER"] | C["WS_SYSMENU"],
               "exstyle": 0, "caption": None, "font": None, "class": None, "menu": None,
               "controls": []}
        while True:
            kind, word = self.next()
            if word == "BEGIN":
                break
            if word == "STYLE":
                dlg["style"] = self.expression()
            elif word == "EXSTYLE":
                dlg["exstyle"] = self.expression()
            elif word == "CAPTION":
                dlg["caption"] = unquote(self.next()[1])
            elif word == "FONT":
                size = self.expression(); self.comma()
                dlg["font"] = (size, unquote(self.next()[1]))
            elif word == "CLASS":
                dlg["class"] = self.text_or_id()
            elif word == "MENU":
                dlg["menu"] = self.next()[1]
            elif word == "LANGUAGE":
                self.expression(); self.comma(); self.expression()
            else:
                raise RcError("unsupported dialog option %r" % word)
        while self.peek()[1] != "END":
            dlg["controls"].append(self.control())
        self.i += 1
        if dlg["caption"] is not None:
            dlg["style"] |= C["WS_CAPTION"]
        if dlg["font"] is not None:
            dlg["style"] |= C["DS_SETFONT"]
        return dlg


def find_dialogs(lines, resolver):
    """Yields (name, id, dialog) for each DIALOG statement in the preprocessed lines."""
    text = "\n".join(lines)
    header = re.compile(r"^\s*(\w+)\s+DIALOG\b(.*)$", re.M)
    for m in header.finditer(text):
        name = m.group(1)
        # The body runs to the END that closes the BEGIN after the header.
        rest = text[m.end(2):]
        body = re.search(r"^\s*BEGIN\b(.*?)^\s*END\b", rest, re.M | re.S)
        if not body:
            raise RcError("DIALOG %s has no BEGIN/END" % name)
        source = m.group(2) + "\n" + rest[:body.end()]
        parser = Parser(tokenize(source), resolver)
        try:
            dlg = parser.dialog(name)
        except RcError as e:
            raise RcError("DIALOG %s: %s" % (name, e))
        res_id = resolver.value(name) if not name.isdigit() else int(name)
        yield name, res_id, dlg


# ---------------------------------------------------------------------------------------------
# Binary DLGTEMPLATE
# ---------------------------------------------------------------------------------------------

def sz_or_ord(value):
    if value is None:
        return struct.pack("<H", 0)
    if isinstance(value, int):
        return struct.pack("<HH", 0xFFFF, value & 0xFFFF)
    return value.encode("utf-16-le") + b"\0\0"


def build_template(dlg):
    out = bytearray()
    x, y, cx, cy = dlg["rect"]
    out += struct.pack("<IIHhhhh", dlg["style"] & 0xFFFFFFFF, dlg["exstyle"] & 0xFFFFFFFF,
                       len(dlg["controls"]), x, y, cx, cy)
    out += sz_or_ord(dlg["menu"])
    out += sz_or_ord(dlg["class"])
    out += sz_or_ord(dlg["caption"] or "")
    if dlg["font"] is not None:
        out += struct.pack("<H", dlg["font"][0]) + sz_or_ord(dlg["font"][1])
    for item in dlg["controls"]:
        while len(out) % 4:
            out += b"\0"
        x, y, cx, cy = item["rect"]
        out += struct.pack("<IIhhhhH", item["style"] & 0xFFFFFFFF, item["exstyle"] & 0xFFFFFFFF,
                           x, y, cx, cy, item["id"] & 0xFFFF)
        out += sz_or_ord(item["class"])
        out += sz_or_ord(item["text"])
        out += struct.pack("<H", 0)  # no creation data
    return bytes(out)


def emit_cpp(path, source_name, dialogs):
    lines = [
        "// Generated by Platform/resources/rc_dialogs.py from %s. Do not edit." % source_name,
        "#include \"rebel_resources.h\"",
        "",
        "namespace {",
    ]
    entries = []
    for name, res_id, blob in dialogs:
        lines.append("// %s" % name)
        lines.append("alignas(4) const unsigned char k_%s[%d] = {" % (name, len(blob)))
        for i in range(0, len(blob), 16):
            lines.append("    " + ", ".join("0x%02x" % b for b in blob[i:i + 16]) + ",")
        lines.append("};")
        entries.append("    {5 /* RT_DIALOG */, %d, k_%s, sizeof(k_%s)}," % (res_id & 0xFFFF, name, name))
    lines.append("const RebelResource k_entries[] = {")
    lines += entries
    lines.append("};")
    lines.append("RebelResourceTable k_table = {k_entries, sizeof(k_entries) / sizeof(k_entries[0]), nullptr};")
    lines.append("[[maybe_unused]] const bool k_registered = (Rebel_Register_Resources(&k_table), true);")
    lines.append("} // namespace")
    lines.append("")
    data = "\n".join(lines)
    if os.path.exists(path) and open(path).read() == data:
        return
    with open(path, "w") as f:
        f.write(data)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("rc")
    ap.add_argument("output")
    ap.add_argument("--define", action="append", default=[])
    ap.add_argument("--include-dir", action="append", default=[])
    args = ap.parse_args()

    defines = {"_WIN32": "1", "RC_INVOKED": "1"}
    for d in args.define:
        k, _, v = d.partition("=")
        defines[k] = v or "1"
    symbols = {}
    try:
        lines = preprocess(args.rc, defines, symbols, args.include_dir)
        resolver = Resolver(symbols)
        dialogs = []
        ids = {}
        for name, res_id, dlg in find_dialogs(lines, resolver):
            if res_id in ids:
                raise RcError("dialogs %s and %s share id %d" % (ids[res_id], name, res_id))
            ids[res_id] = name
            dialogs.append((name, res_id, build_template(dlg)))
    except RcError as e:
        sys.exit("%s: error: %s" % (args.rc, e))
    emit_cpp(args.output, os.path.basename(args.rc), dialogs)
    print("rc_dialogs: %d dialogs from %s" % (len(dialogs), os.path.basename(args.rc)))


if __name__ == "__main__":
    main()
