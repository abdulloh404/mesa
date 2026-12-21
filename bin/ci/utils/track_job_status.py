#!/usr/bin/env python3
# Copyright © 2026 Collabora Ltd.
# For the dependencies, see the requirements.txt
# SPDX-License-Identifier: MIT

from collections import defaultdict
from collections.abc import MutableMapping
from typing import Iterator


class TrackJobStatus(MutableMapping):
    """
    A dict-like class (str -> str) that tracks the jobs and their status,
    and count how many are on each status.
    """

    def __init__(self, *args, **kwargs):
        self._job_status: dict[str, str] = {}
        self._status_ctrs: dict[str, int] = defaultdict(int)
        self._status_delta: dict[str, int] = defaultdict(int)
        self.update(*args, **kwargs)

    # MutableMapping section

    def __getitem__(self, key: str) -> str:
        return self._job_status[key]

    def __setitem__(self, key: str, value: str) -> None:
        if not isinstance(key, str) or not isinstance(value, str):
            raise TypeError("Both keys and values must be strings")
        if key in self._job_status:
            # assign the same value that is recorded,
            # nothing to do with counters
            if (old_job_status := self._job_status[key]) == value:
                return
            self._decrease(old_job_status)
        self._job_status[key] = value
        self._increase(value)

    def __delitem__(self, key: str) -> None:
        self._decrease(self._job_status.pop(key))

    def __iter__(self) -> Iterator[str]:
        return iter(self._job_status)

    def __len__(self) -> int:
        return len(self._job_status)

    def __repr__(self) -> str:
        return f"{type(self).__name__}({self._job_status!r})"

    # Ctrs section

    def _increase(self, status: str) -> None:
        self._status_ctrs[status] += 1
        self._status_delta[status] += 1

    def _decrease(self, status: str) -> None:
        self._status_ctrs[status] -= 1
        if self._status_ctrs[status] == 0:
            del self._status_ctrs[status]
        self._status_delta[status] -= 1

    # Report and reset the change counter

    def report(self) -> str:
        stata = sorted(set(self._status_ctrs) | set(self._status_delta))
        parts = []
        for status in stata:
            part = f"{status}: {self._status_ctrs.get(status, 0)}"
            if delta := self._status_delta.get(status, 0):
                part += f" ({delta:+d})"
            parts.append(part)
        self._status_delta.clear()
        return ", ".join(parts)
