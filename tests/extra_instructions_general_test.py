"""tools/extra_instructions.py on a made-up image and report: what it writes for the returns on a comparison's
summary bit (bsolr, bnslr) and that a hint of the thread's priority to the processor gets no hook.

    python -B tests/extra_instructions_general_test.py

Needs no game file: the title's image, its code section and its configuration are stand-ins made here. The title
the tool is run as is one of its own list of those that take the general set; on a tree where that list is empty
(a mirror, or none brought up since) those cases are skipped."""
import contextlib
import io
import re
import runpy
import struct
import sys
import tempfile
import types
import unittest
import warnings
from pathlib import Path

TOOL = Path(__file__).resolve().parents[1] / "tools" / "extra_instructions.py"
BASE = 0x82000000
CODE = 0x82001000
CONFIGURATION = '[main]\nfile_path = "nothing"\n'

# Hand-assembled. bclr is 19 << 26 | BO << 21 | BI << 16 | 16 << 1 | LK; BO 4 branches when the bit is clear, 12
# when it is set, and its two low bits are the predicted direction; BI is 4 * field + (0 lt, 1 gt, 2 eq, 3 so).
BNSLR_CR6 = 0x4C9B0020          # BO 4, BI 27
BNSLR_CR0 = 0x4C830020          # BO 4, BI 3
BNSLR_CR6_LIKELY = 0x4CFB0020   # BO 7: the same branch, predicted taken
BSOLR_CR6 = 0x4D9B0020          # BO 12, BI 27
BNELR_CR6 = 0x4C9A0020          # BO 4, BI 26: the eq bit, not the summary
BNSLRL_CR6 = 0x4C9B0021         # with the link
# or rA,rS,rB is 31 << 26 | S << 21 | A << 16 | B << 11 | 444 << 1 | Rc; the hints are S = A = B of 1, 2 and 3.
CCTPL, CCTPM, CCTPH = 0x7C210B78, 0x7C421378, 0x7C631B78
OR_R3_RECORDING = 0x7C631B79    # or. r3,r3,r3 sets cr0: not a hint


def general_title():
    """A title that takes the general set, by the tool's own list; None on a tree where it names none."""
    listed = re.search(r"^GENERAL = \{([^}]*)\}", TOOL.read_text(encoding="utf-8"), re.M)
    names = re.findall(r'"([^"]+)"', listed.group(1)) if listed else []
    return min(names) if names else None


def configurations(name, instructions, runs=1):
    """The tool run `runs` times as the title `name` over (word, reported mnemonic) pairs laid from CODE on: what
    it added to the configuration after each run."""
    with tempfile.TemporaryDirectory() as directory:
        toml = Path(directory) / "TITLE.toml"
        toml.write_text(CONFIGURATION, encoding="utf-8", newline="\n")
        report = Path(directory) / "recomp.log"
        report.write_text("".join(f"Unrecognized instruction at 0x{CODE + 4 * i:X}: {mnemonic}\n"
                                  for i, (_, mnemonic) in enumerate(instructions)), encoding="utf-8")
        image = bytes(CODE - BASE) + b"".join(struct.pack(">I", word) for word, _ in instructions)
        fake = types.ModuleType("title")
        fake.NAME, fake.BASE, fake.TOML = name, BASE, str(toml)
        fake.image = lambda: image
        fake.code = lambda img: [(CODE, 4 * len(instructions))]
        before, argv = sys.modules.get("title"), sys.argv
        sys.modules["title"], sys.argv = fake, [str(TOOL), str(report)]
        added = []
        try:
            for _ in range(runs):
                # The tool is a script that ends with its process: it leaves its files to be closed with it.
                with contextlib.redirect_stdout(io.StringIO()), warnings.catch_warnings():
                    warnings.simplefilter("ignore", ResourceWarning)
                    runpy.run_path(str(TOOL), run_name="__main__")
                text = toml.read_text(encoding="utf-8")
                assert text.startswith(CONFIGURATION), "the tool rewrote what stands before its section"
                added.append(text[len(CONFIGURATION):])
        finally:
            sys.argv = argv
            if before is None:
                del sys.modules["title"]
            else:
                sys.modules["title"] = before
    return added


def run(name, instructions):
    """One run: each address's hook ({address: its lines but the address}), and the text the tool added."""
    text = configurations(name, instructions)[0]
    hooks = {}
    for entry in text.split("\n[[midasm_hook]]\n")[1:]:
        lines = entry.split("\n#", 1)[0].strip().split("\n")
        address = next(line for line in lines if line.startswith("address = "))
        hooks[int(address.split(" = ")[1], 16)] = [line for line in lines if line != address]
    return hooks, text


class GeneralSetTest(unittest.TestCase):
    def setUp(self):
        self.title = general_title()
        if self.title is None:
            self.skipTest("tools/extra_instructions.py names no title that takes the general set")

    def test_bnslr_returns_when_the_summary_bit_is_clear(self):
        hooks, _ = run(self.title, [(BNSLR_CR6, "bnslr"), (BNSLR_CR0, "bnslr"), (BNSLR_CR6_LIKELY, "bnslr")])
        for i, field in enumerate(("cr6", "cr0", "cr6")):
            address = CODE + 4 * i
            # The hook says whether the bit is set: set, the code goes on at the next instruction; clear, the
            # function returns.
            self.assertEqual(hooks[address], ['name = "PpcCrSummary"', f'registers = ["{field}"]',
                                              f"jump_address_on_true = 0x{address + 4:08X}", "return_on_false = true"])

    def test_bsolr_returns_when_it_is_set(self):
        hooks, _ = run(self.title, [(BSOLR_CR6, "bsolr"), (BNSLR_CR6, "bnslr")])
        self.assertEqual(hooks[CODE], ['name = "PpcCrSummary"', 'registers = ["cr6"]',
                                       "return_on_true = true", f"jump_address_on_false = 0x{CODE + 4:08X}"])
        self.assertEqual(hooks[CODE + 4][2:], [f"jump_address_on_true = 0x{CODE + 8:08X}", "return_on_false = true"])

    def test_what_is_not_a_bnslr_is_refused(self):
        for word in (BSOLR_CR6, BNELR_CR6, BNSLRL_CR6):
            with self.assertRaises(SystemExit, msg=f"{word:08X}"):
                run(self.title, [(word, "bnslr")])

    def test_a_priority_hint_gets_no_hook(self):
        hooks, text = run(self.title, [(CCTPH, "cctph"), (BNSLR_CR6, "bnslr"), (CCTPL, "cctpl"), (CCTPH, "cctph"),
                                       (CCTPM, "cctpm")])
        self.assertEqual(sorted(hooks), [CODE + 4])
        self.assertIn("bnslr (1)", text)
        self.assertIn("# No hook: cctph (2), cctpl (1), cctpm (1).", text)
        # Nothing of a hint is in the hooks' own summary, which says each of its instructions is stepped over.
        self.assertNotIn("cctp", text.split("# No hook:")[0])

    def test_no_hint_no_line(self):
        _, text = run(self.title, [(BNSLR_CR6, "bnslr")])
        self.assertNotIn("No hook", text)

    def test_another_encoding_under_a_hint_s_name_is_refused(self):
        for word, mnemonic in ((OR_R3_RECORDING, "cctph"), (CCTPL, "cctph"), (CCTPH, "cctpm")):
            with self.assertRaises(SystemExit, msg=f"{word:08X} as {mnemonic}"):
                run(self.title, [(word, mnemonic)])

    def test_running_it_again_changes_nothing(self):
        """The line after the hooks is part of what the next run replaces."""
        first, second = configurations(self.title, [(CCTPH, "cctph"), (BNSLR_CR6, "bnslr")], runs=2)
        self.assertEqual(first, second)
        self.assertEqual(first.count("# No hook:"), 1)


class EarlierTitlesTest(unittest.TestCase):
    """A title of the earlier table is told of an instruction it has no function for as it was, a hint too."""

    def test_a_hint_is_no_exception_for_them(self):
        for word, mnemonic in ((CCTPH, "cctph"), (BNSLR_CR6, "bnslr")):
            with self.assertRaisesRegex(SystemExit, "has no function"):
                run("aw", [(word, mnemonic)])


if __name__ == "__main__":
    unittest.main()
