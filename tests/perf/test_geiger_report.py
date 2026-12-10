#!/usr/bin/env python3
"""Unit checks for geiger-report's symbol attribution.

geiger-report (third_party/geiger/host/geiger-report) is the reader for every
profile this tree takes.  Before it, the tree had two readers of its own,
tools/prof-report.py and tools/profiler/profreport.py, and each had this bug
in its own form.  These checks came from both and now hold Geiger's reader to
the same property.

WHY THIS EXISTS.  Under -ffunction-sections one object contributes SEVERAL
.text sections at several output addresses, and nm reports every symbol at
offset 0 -- of its OWN section.  Adding `addr + value` for each symbol at each
contribution therefore put every symbol of the object at every one of its
addresses, and the report handed out whichever name sorted last.  One reader
matched only the bare ".text"; the other COLLAPSED every ".text.<name>" to
".text" before the suffix could be used.

The measured consequence: _nx_tcp_socket_state_data_check runs on every
received segment, and the profile named _nx_tcp_socket_state_data_trim_front
instead, at 2.4-2.6%, leaving data_check out of the table entirely.  Reading
that as "the peer is sending duplicate data" survived until the stack's own
counters said 0 retransmitted, 0 dropped, 0 out of order.

ld already wrote which function each contribution is.  ".text._nx_tcp_..." is
not a hint, it is the name.  These checks hold the parser to using it.

Hermetic: a synthetic map and a stubbed nm, so it needs no toolchain, no
build and no emulator.
"""

import importlib.machinery
import importlib.util
import os
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
REPORT = os.path.join(ROOT, "third_party", "geiger", "host", "geiger-report")

# No .py suffix, so the loader has to be named.
_loader = importlib.machinery.SourceFileLoader("geiger_report", REPORT)
_spec = importlib.util.spec_from_loader("geiger_report", _loader)
prof = importlib.util.module_from_spec(_spec)
sys.modules["geiger_report"] = prof
_loader.exec_module(prof)


def symbols(rows):
    """The table without its [module] marker rows, which are bookkeeping."""
    return [(a, n, m) for a, n, m in rows if not n.startswith("[")]


class StubbedNm(unittest.TestCase):
    NM_SYMS = []

    def setUp(self):
        self._real_nm = prof.nm_symbols
        prof.nm_symbols = lambda nm, path, member=None: list(self.NM_SYMS)
        self._tmp = tempfile.TemporaryDirectory()
        self.tmp = self._tmp.name

    def tearDown(self):
        prof.nm_symbols = self._real_nm
        self._tmp.cleanup()

    def write(self, name, text):
        p = os.path.join(self.tmp, name)
        with open(p, "w") as fh:
            fh.write(text)
        return p


# Three functions out of ONE archive member, exactly as ld lays them out, and
# exactly the trio that produced the wrong answer on the real image.
NETX_MAP = """
 .text._nx_tcp_socket_state_data_trim
                0x000000000004cd64       0x64 libnetxduo.a(nx_tcp.c.obj)
                0x000000000004cd64                _nx_tcp_socket_state_data_trim
 .text._nx_tcp_socket_state_data_trim_front
                0x000000000004cdc8       0xa8 libnetxduo.a(nx_tcp.c.obj)
                0x000000000004cdc8                _nx_tcp_socket_state_data_trim_front
 .text._nx_tcp_socket_state_data_check
                0x000000000004ce70      0x534 libnetxduo.a(nx_tcp.c.obj)
                0x000000000004ce70                _nx_tcp_socket_state_data_check
"""


class ArchiveMemberTests(StubbedNm):
    # What nm says about that object: every one of them at offset zero, which
    # is the whole trap.  The leading underscore is the assembler's, on top of
    # the C name's own, so these carry two and the section names carry one.
    NM_SYMS = [
        (0, "T", "__nx_tcp_socket_state_data_trim"),
        (0, "T", "__nx_tcp_socket_state_data_trim_front"),
        (0, "T", "__nx_tcp_socket_state_data_check"),
    ]

    def table(self):
        mp = self.write("t.map", NETX_MAP)
        # build_symbol_table checks the archive exists before asking nm.
        self.write("libnetxduo.a", "")
        return symbols(prof.build_symbol_table("nm", mp, self.tmp)[".text"])

    def test_the_section_name_picks_the_symbol(self):
        got = {addr: name for addr, name, _mod in self.table()}
        self.assertEqual(got.get(0x4cd64), "__nx_tcp_socket_state_data_trim")
        self.assertEqual(got.get(0x4cdc8),
                         "__nx_tcp_socket_state_data_trim_front")
        self.assertEqual(got.get(0x4ce70),
                         "__nx_tcp_socket_state_data_check")

    def test_no_symbol_is_joined(self):
        """A '|' here is the report saying it cannot tell them apart."""
        joined = [n for _a, n, _m in self.table() if "|" in n]
        self.assertEqual(joined, [])

    def test_data_check_is_not_swallowed(self):
        """The regression itself: data_check must appear, at its own address.

        Before the fix every name landed at all three addresses and the last
        one sorted won, so the function that runs on every received segment
        was absent from the report."""
        names = [n for _a, n, _m in self.table()]
        self.assertIn("__nx_tcp_socket_state_data_check", names)

    def test_parse_map_reports_the_section_suffix(self):
        rows = prof.parse_map(self.write("t.map", NETX_MAP))
        self.assertEqual([r[1] for r in rows],
                         ["_nx_tcp_socket_state_data_trim",
                          "_nx_tcp_socket_state_data_trim_front",
                          "_nx_tcp_socket_state_data_check"])


# Two functions out of ONE object, both at nm offset 0: the smallest case that
# shows the collision.  Before the fix both names land at both addresses;
# after it .text.foo owns 0x1000 and .text.bar owns 0x2000, because ld wrote
# the name in the section header.
SINGLE_MAP = """
 .text.foo
                0x0000000000001000       0x40 single.o
                0x0000000000001000                _foo
 .text.bar
                0x0000000000002000       0x40 single.o
                0x0000000000002000                _bar
"""


class SingleObjectTests(StubbedNm):
    NM_SYMS = [
        (0, "T", "_foo"),
        (0, "T", "_bar"),
    ]

    def setUp(self):
        super().setUp()
        self.write("single.o", "")

    def table(self, text=SINGLE_MAP):
        return prof.build_symbol_table("nm", self.write("t.map", text),
                                       self.tmp)[".text"]

    def test_the_section_name_picks_the_symbol(self):
        got = {addr: name for addr, name, _mod in symbols(self.table())}
        self.assertEqual(got.get(0x1000), "_foo")
        self.assertEqual(got.get(0x2000), "_bar")

    def test_no_name_at_the_other_address(self):
        """Before the fix both names landed at both addresses."""
        got = {addr: name for addr, name, _mod in symbols(self.table())}
        self.assertNotEqual(got.get(0x1000), "_bar")
        self.assertNotEqual(got.get(0x2000), "_foo")

    def test_parse_map_reports_the_section_suffix(self):
        rows = prof.parse_map(self.write("t.map", SINGLE_MAP))
        self.assertEqual([r[1] for r in rows], ["foo", "bar"])
        self.assertEqual([r[0] for r in rows], [".text", ".text"])

    def test_a_bare_text_section_still_parses(self):
        """-ffunction-sections is not on everywhere; the plain form must keep
        working, and it has no single symbol to name."""
        rows = prof.parse_map(self.write(
            "bare.map", " .text          0x0000000000001000       0x40 "
                        "single.o\n"))
        self.assertEqual(len(rows), 1)
        self.assertEqual(rows[0][0], ".text")
        self.assertIsNone(rows[0][1])

    def test_an_unmatched_section_names_the_module_alone(self):
        """A named section nothing in the object matches must not spread the
        object's symbols across its address -- that is the collision the
        filter exists to prevent -- it names the contribution by module
        alone."""
        rows = self.table(" .text.baz\n"
                          "                0x0000000000003000       0x40 single.o\n")
        self.assertEqual({a for a, _n, _m in rows}, {0x3000})
        self.assertEqual({n for _a, n, _m in rows}, {"[single.o]"})


if __name__ == "__main__":
    unittest.main()
