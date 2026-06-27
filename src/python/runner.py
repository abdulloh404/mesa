#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright © 2025 Intel Corporation

"""Helper script to run python programs.

This injects the global python path automatically, before chaining the desired
script. This is more-or-less equivalent to a shell script that sets some
environment variables before calling `exec $?`

For this to work the script must define a function with the signature
`main() -> int | None`.
"""

from __future__ import annotations
import argparse
import importlib.util
import os
import sys
import typing

if typing.TYPE_CHECKING:

    _CommonPaths = typing.Literal['nir']

    class Arguments(typing.Protocol):

        script: str
        source_root: str
        python_paths: list[str]
        script_args: list[str]
        depfile: str | None
        main_output: str

    class Module(typing.Protocol):

        main: typing.Callable[[], int | None]


def _insert_python_paths(args: Arguments) -> None:
    """Insert the extra paths into the sys path.

    Adds the following paths (in lowest to highest priority):
      - The path the script to be run is in
      - The src/python common path
      - Any paths added via the python-path option
    """
    # Insert the path for the script itself
    sys.path.insert(0, os.path.dirname(args.script))

    # Insert src/python
    sys.path.insert(0, os.path.dirname(__file__))

    # Insert --python-path
    for path in reversed(args.python_paths):
        sys.path.insert(0, os.path.join(args.source_root, path))


def _parse_arguments() -> Arguments:
    """Separate arguments to this script and those to the next script."""
    parser = argparse.ArgumentParser()
    parser.add_argument(
        'script',
        help="The script to run"
    )
    parser.add_argument(
        '--python-path',
        action='append',
        default=[],
        dest='python_paths',
        help="Additional python paths to add before invoking the script. "
             "Paths are added in reverse order.",
    )
    parser.add_argument(
        '--depfile',
        action='store',
        default=None,
        help='Path to write a depfile with all loaded python modules.'
    )
    parser.add_argument(
        'script_args',
        nargs=argparse.REMAINDER,
    )

    # These are private arguments we'll wrap up oursevles
    parser.add_argument(
        '--source-root',
        action='store',
        required=True
    )
    parser.add_argument(
        '--main-output',
        action='store',
        required=True
    )

    return typing.cast('Arguments', parser.parse_args())


def _depfile_quote(text: str) -> str:
    """Make compatible quoting rules for ninja."""
    return text.replace('$', '$$').replace(' ', '\\ ').replace('#', '\\#')


def _write_depfile(args: Arguments) -> None:
    """Write out a Make compatible depfiles"""
    if args.depfile is None:
        return

    deps: list[str] = []
    for name, mod in sys.modules.items():
        # __main__ is the loaded script, which is already an input, we don't
        # need a depfile entry. It also introduces special handling requirements
        if name == '__main__':
            continue

        spec = mod.__spec__

        if spec is None or not spec.has_location:
            continue

        # the above has_location check should cover this
        assert spec.origin is not None
        deps.append(spec.origin)

    with open(args.depfile, 'w', encoding='ascii') as f:
        f.write('{}: {}'.format(
            _depfile_quote(args.main_output),
            ' '.join(_depfile_quote(d) for d in deps)
        ))


def _import_module(path: str) -> Module:
    """Fancy code to import a python module by name.
    
    This allows the script to be run in process, avoiding an additional process
    being spawned.
    """
    name = os.path.splitext(os.path.basename(path))[0]
    spec = importlib.util.spec_from_file_location(name, path)
    assert spec is not None, \
        f'failed to create spec for {path}, is it specified correctly?'
    mod = importlib.util.module_from_spec(spec)
    sys.modules[name] = mod
    assert spec.loader is not None, 'WAT'
    spec.loader.exec_module(mod)
    return typing.cast('Module', mod)


def main() -> int | None:
    args = _parse_arguments()

    _insert_python_paths(args)

    mod = _import_module(args.script)

    # Reset argv for the called script, removing arguments that are specific to
    # the loader
    old_argv = sys.argv
    try:
        sys.argv = [args.script] + args.script_args
        ret = mod.main()
    finally:
        # restore to make errors more useful
        sys.argv = old_argv

    if ret is not None and ret != 0:
        return ret

    _write_depfile(args)

    return ret


if __name__ == "__main__":
    sys.exit(main())
