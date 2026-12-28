# SPDX-License-Identifier: AGPL-3.0-or-later
"""Holds `ghostnote-cli app-commands` to the app's commands (ADR-0233): every
command the window has (a menu item's `command:` id, a menu item without one,
an id the command palette gives its own commands, or a family of them such as
"entry.value." + a value or the forms of a symbol) is in the table, by its
steps or as needing the window, and the table has no command the window has
not. Each ghostnote-cli command the table names is one there is.

    app_commands.py BUILD QML_DIR

Prints how many commands it found of each kind; exits with 1 and says which
when the table and the window differ."""

import json
import pathlib
import re
import subprocess
import sys


def cli_path(build: pathlib.Path) -> pathlib.Path:
    for name in ("ghostnote-cli.exe", "ghostnote-cli"):
        path = build / "bin" / name
        if path.is_file():
            return path
    raise SystemExit(f"no ghostnote-cli in {build / 'bin'}")


def run(cli: pathlib.Path, *args: str) -> str:
    done = subprocess.run([str(cli), *args], capture_output=True, check=False)
    if done.returncode != 0:
        raise SystemExit(f"ghostnote-cli {' '.join(args)} failed: {done.stderr.decode()}")
    return done.stdout.decode("utf-8")


def panel_ids(names: str) -> dict[str, str]:
    """The command of each panel, by the panel's name (PanelNames.command())."""
    body = names[names.index("function command("):]
    return dict(re.findall(r'case "([^"]+)":\s*return "([^"]+)"', body))


def menu_items(main: str, panels: dict[str, str]) -> tuple[set[str], int]:
    """The `command:` ids of the menu items, and how many items have none. One
    that only draws others is none of its own, as in the palette. A panel's row
    has the command of its panel."""
    ids = {panels[name] for name in
           re.findall(r'\bPanelAct \{[^{}]*?\bpanel: "([^"]+)"', main)}
    unnamed = 0
    for match in re.finditer(r"\n( *)(?:\w+: )?(?:AppMenuItem|MenuAct) \{", main):
        indent = match.group(1)
        end = main.find("\n" + indent + "}", match.end())
        block = main[match.end():end]
        command = re.search(r'\bcommand:\s*(?:[^\n]*\?\s*\()?"([^"]+)"( \+ )?', block)
        if command:
            ids.add(command.group(1) + "*" if command.group(2) else command.group(1))
        elif not re.search(r"\bdraws: true\b", block):
            unnamed += 1
    return ids, unnamed


def palette_ids(palette: str) -> set[str]:
    """The ids the palette gives its own commands: "entry.value.*" for those
    it builds from a prefix and a name."""
    ids: set[str] = set()
    for match in re.finditer(r'\b(?:atCaret|entry)\("([^"]+)"( \+ )?', palette):
        if match.group(1).startswith("menu:"):
            continue  # how the palette names a menu's items, listed by their menu
        ids.add(match.group(1) + "*" if match.group(2) else match.group(1))
    return ids


# The symbols that open a dialog, which the menus have: not in the palette
# (SymbolPanel::commands()).
DIALOG_SYMBOLS = {"text", "lyrics", "chord", "measure", "section"}


def symbol_ids(catalogue: str) -> set[str]:
    """The palette's families of a symbol of the catalogue each (ADR-0477):
    "symbol.slide.*" for its forms and amounts."""
    ids = set(re.findall(r'\.id = "([^"]+)"', catalogue))
    return {f"symbol.{symbol}.*" for symbol in ids - DIALOG_SYMBOLS}


# Piano roll menu commands handled directly inside the window; their CLI step
# equivalents live under `roll-*` in `ghostnote-cli edit`.
PIANO_ROLL_WINDOW_COMMANDS = {
    "roll.previousNote",
    "roll.nextNote",
    "roll.higherNote",
    "roll.lowerNote",
    "roll.extendPrevious",
    "roll.extendNext",
    "roll.moveEarlier",
    "roll.moveLater",
    "roll.shorten",
    "roll.lengthen",
    "roll.transposeUp",
    "roll.transposeDown",
    "roll.stringUp",
    "roll.stringDown",
    "roll.delete",
    "roll.velocityUp",
    "roll.velocityDown",
    "roll.scaleVelocitiesUp",
    "roll.scaleVelocitiesDown",
    "roll.resetVelocity",
    "roll.togglePlayedMode",
    "roll.resetTiming",
    "roll.quantize",
    "roll.humanize",
}


def main() -> int:
    build, qml = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
    cli = cli_path(build)
    menus, unnamed = menu_items((qml / "Main.qml").read_text(encoding="utf-8"),
                                panel_ids((qml / "PanelNames.qml").read_text(encoding="utf-8")))
    palette = palette_ids((qml / "CommandPalette.qml").read_text(encoding="utf-8"))
    # What the palette lists as symbols is what the catalogue has.
    if "symbol.*" in palette:
        catalogue = (qml.parent / "src" / "symbol_table.hpp").read_text(encoding="utf-8")
        palette = (palette - {"symbol.*"}) | symbol_ids(catalogue)
    table = json.loads(run(cli, "--json", "app-commands"))["commands"]
    ids = [command["id"] for command in table]
    listed_unnamed = [i for i in ids if i.startswith("menu: ")]
    named = {i for i in ids if not i.startswith("menu: ")}
    problems = []
    if len(ids) != len(set(ids)):
        problems.append("an id listed twice: "
                        + ", ".join(sorted({i for i in ids if ids.count(i) > 1})))
    for missing in sorted((menus | palette) - named - PIANO_ROLL_WINDOW_COMMANDS):
        problems.append(f"a command of the window not in the table: {missing}")
    for stale in sorted(named - (menus | palette)):
        problems.append(f"a command in the table the window has not: {stale}")
    if len(listed_unnamed) != unnamed:
        problems.append(f"{unnamed} menu items without an id, {len(listed_unnamed)} in the "
                        "table: give the new one an id, or list it as \"menu: ...\"")
    subcommands = set(re.findall(r"^  ([a-z][a-z-]*)\b", run(cli, "--help"), re.MULTILINE))
    for command in table:
        if "command" in command and command["command"].split()[0] not in subcommands:
            problems.append(f"{command['id']}: no command {command['command']}")
    print(f"{len(menus)} menu commands, {unnamed} menu items without an id, "
          f"{len(palette)} of the palette; the table: {len(ids)} commands")
    for problem in problems:
        print(problem)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
