# Tests without a board

```sh
sudo apt install build-essential acpica-tools   # once
scripts/tests/run.sh
```

It takes about a minute and prints a table. `scripts/tests/run.sh acpi` runs only the tests with "acpi" in their name. The same script runs for every push and pull request (`.github/workflows/quick-checks.yml`).

| Test | What it catches |
| --- | --- |
| `fwcheck/acpi.py` | ACPI tables that do not compile, a changed address, interrupt or hardware ID, two devices with the same ID, a device without a Windows driver |
| `fwcheck/sources.py` | a platform that will not build, a missing file, a build that takes the newest state of another repository, a Chinese character without a glyph |
| `*-host/` | a driver's logic, compiled for the PC with made-up hardware |
| `scripts/test_new_board.py` | `scripts/new-board.py` makes a board with a name, a GUID or a pin of another board in it, or changes an existing one |

**You changed an ACPI table on purpose?** Run `python3 scripts/tests/fwcheck/acpi.py update`, read `git diff scripts/tests/fwcheck/ref` and commit it with your change. A new `_HID` also needs a line in `fwcheck/ids.txt`.

**A line "known: ..."** is a fault that is known and does not fail the run; `fwcheck/config.toml` says why it is there.

**A new test** is a folder here with a `Makefile` that has a `run` target. `eqos-host/` is a small one to copy.
