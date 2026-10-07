#!/usr/bin/python3
#
# Copyright 2025 Valve Corporation
# SPDX-License-Identifier: MIT

import argparse
import csv
import enum
import itertools
import os
import shlex
import subprocess
import sys
from dataclasses import dataclass

from pydantic import BaseModel, computed_field, field_validator, model_validator
from unidecode import unidecode


def _normalize(x: str) -> str:
    return unidecode(x.lower())


class Person(BaseModel):
    full_name: str
    email: str
    nickname: str

    # Mypy struggles with computed fields and properties, so we ignore misc type
    # errors for them.

    @computed_field  # type: ignore[misc]
    @property
    def full_name_norm(self) -> str:
        return _normalize(self.full_name)

    @computed_field  # type: ignore[misc]
    @property
    def email_norm(self) -> str:
        return _normalize(self.email)

    @field_validator("nickname", mode="before")
    @classmethod
    def validate_nickname(cls, v: str) -> str:
        return _normalize(v)

    @model_validator(mode="before")
    @classmethod
    def _convert_list_to_dict(cls, values: dict | list[str] | tuple[str, ...]) -> dict:
        """Convert a list or tuple of values to a dictionary keyed by model field names.

        Pydantic expects to get a dictionary of field names to values, but since
        we're loading from CSV we don't have that, instead we get a list of field values.
        This validator associates the list or tuple of values with the
        corresponding model field names before normal validation happens.

        :param values: The input values, either a dictionary or a list/tuple of
            field values.
        :return: A dictionary of field names to values.
        """
        if isinstance(values, (list, tuple)):
            field_names = list(cls.model_fields)
            return dict(itertools.zip_longest(field_names, values))
        return values


def load_people() -> list[Person]:
    filename = "people.csv"
    path = os.path.join(os.path.dirname(os.path.realpath(__file__)), filename)
    with open(path, "r") as f:
        reader = csv.reader(f, skipinitialspace=True)
        return [Person.model_validate(row) for row in reader]


def find_person(x: str) -> Person | None:
    x = _normalize(x)

    people = load_people()

    # First, try to exactly match username
    for row in people:
        if x == row.nickname:
            return row

    # Next, try to exactly match fullname
    for row in people:
        if x == row.full_name_norm:
            return row

    # Now we get fuzzy. Try to match a first name.
    candidates = [r for r in people if r.full_name_norm.split(" ")[0] == x]
    if len(candidates) == 1:
        return candidates[0]

    # Or a last name?
    candidates = [r for r in people if x in r.full_name_norm.split(" ")]
    if len(candidates) == 1:
        return candidates[0]

    # Well, frick.
    return None


# Self-test... is it even worth find a unit test framework for this?
TEST_CASES = {
    "gfxstrand": "faith.ekstrand@collabora.com",
    "Faith": "faith.ekstrand@collabora.com",
    "faith": "faith.ekstrand@collabora.com",
    "briano": "ivan.briano@intel.com",
    "schurmann": "daniel@schuermann.dev",
    "Schürmann": "daniel@schuermann.dev",
}

for test in TEST_CASES:
    a, b = find_person(test), TEST_CASES[test]
    if a is None or a.email != b:
        print(test, a, b)
    assert a is not None and a.email == b


class Mode(enum.Enum):
    ACK =  enum.auto()
    TEST = enum.auto()
    REVIEW = enum.auto()


@dataclass(frozen=True)
class Arguments:
    person: list[str]
    mode: Mode
    dry_run: bool
    rebase: str | None


def parse_args() -> Arguments:
    parser = argparse.ArgumentParser(prog="rb", description="Add review trailers")
    parser.add_argument(
        "person", nargs="+", help="Reviewer's username, first name, or full name"
    )
    t_parser = parser.add_mutually_exclusive_group()
    t_parser.add_argument(
        "-a", "--ack", action="store_true", help="Apply an acked-by tag"
    )
    t_parser.add_argument(
        "-t", "--test", action="store_true", help="Apply a tested-by tag"
    )
    parser.add_argument(
        "-d", "--dry-run", action="store_true", help="Print trailer without applying"
    )
    parser.add_argument(
        "-r",
        "--rebase",
        nargs="?",
        help="Rebase on the specified branch applying tags to all commits",
    )
    args = parser.parse_args()

    if args.ack:
        mode = Mode.ACK
    elif args.test:
        mode = Mode.TEST
    else:
        mode = Mode.REVIEW

    return Arguments(
        person=args.person,
        mode=mode,
        dry_run=args.dry_run,
        rebase=args.rebase,
    )


def _rebase(args: Arguments) -> int:
    """Rebase the current branch on the specified branch, applying review
    trailers to all commits.

    :param args: The command-line arguments parsed into an Arguments object.
    :return: The return code from the git rebase command.
    """
    assert args.rebase is not None

    relevant_args = [sys.argv[0]]
    match args.mode:
        case Mode.ACK:
            relevant_args.append("--ack")
        case Mode.TEST:
            relevant_args.append("--test")

    relevant_args += args.person

    cmd = f"python3 {' '.join(relevant_args)}"
    rebase = ["git", "rebase", "--exec", cmd, args.rebase]

    if args.dry_run:
        print(" ".join([shlex.quote(s) for s in rebase]))
        returncode = 0
    else:
        returncode = subprocess.run(rebase, check=False).returncode

    return returncode


def _apply_trailers(args: Arguments) -> int:
    """Apply review trailers to the current commit based on the provided
    arguments.

    :param args: The command-line arguments parsed into an Arguments object.
    :return: 0 if trailers were applied successfully, 1 if there were staged
        changes preventing application.
    """
    match args.mode:
        case Mode.ACK:
            tag = "Acked-by"
        case Mode.TEST:
            tag = "Tested-by"
        case Mode.REVIEW:
            tag = "Reviewed-by"

    trailer_tmpl = f"{tag}: {{full_name}} <{{email}}>"

    for p in args.person:
        person = find_person(p)
        if person is None:
            print(f"Could not uniquely identify {p}, skipping")
            continue

        trailer = trailer_tmpl.format(full_name=person.full_name, email=person.email)

        if args.dry_run:
            print(trailer)
            continue

        diff_index = subprocess.run(
            ["git", "diff-index", "--quiet", "--cached", "HEAD", "--"], check=False
        )
        if diff_index.returncode != 0:
            print("You have staged changes.")
            print("Please commit before applying review tags.")
            return 1

        env = os.environ.copy()
        env["GIT_EDITOR"] = f'git interpret-trailers --trailer  "{trailer}" --in-place'
        subprocess.run(["git", "commit", "--amend"], env=env, check=True)

    return 0


def main() -> int:
    args = parse_args()

    # If we are rebasing, let git reinvoke this script with the rebase related
    # arguments stripped.
    if args.rebase is not None:
        return _rebase(args)

    return _apply_trailers(args)


if __name__ == "__main__":
    sys.exit(main())
