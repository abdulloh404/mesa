#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
Retry the jobs of a GitLab pipeline that failed on infra or network errors,
so a merge pipeline doesn't fail on a flaky runner or registry.

Watches one pipeline until it finishes, or follows Marge's pipelines from one
MR to the next. Retries every failed job (not allow_failure) whose
failure_reason is runner_system_failure or api_failure, or whose log tail
shows an HTTP 5xx or a common network error. Other failures are only logged;
no job is ever canceled or started. The pipeline status is checked every few
seconds, so a retry lands before Marge sees the pipeline fail.
"""

import argparse
import logging
import re
import time
from typing import Callable, Optional

from gitlab.v4.objects import Project, ProjectJob, ProjectMergeRequest, ProjectPipeline
from gitlab_common import (GITLAB_URL, get_gitlab, get_gitlab_pipeline_from_url,
                           get_gitlab_project, get_server_and_project_from_url,
                           get_token_from_default_dir, read_token)

INFRA_REASONS = ("runner_system_failure", "api_failure")
ACTIVE = ("created", "waiting_for_resource", "preparing", "pending", "running")
FAST_POLL = 2   # seconds between pipeline status checks
NET_ERROR = re.compile(
    r"(HTTP[/ 0-9.]*\s*(status\s*)?(code\s*)?:?\s*5\d\d\b"
    r"|returned error:\s*5\d\d\b"
    r"|status(\s*code)?[:= ]\s*5\d\d\b"
    r"|\b5\d\d (Internal Server Error|Bad Gateway|Service Unavailable|Gateway Time-?out)"
    r"|failed to pull image|unexpected EOF|connection reset by peer"
    r"|connection refused|TLS handshake timeout|i/o timeout"
    r"|Connection timed out|Could not resolve host)",
    re.I)

log = logging.info


def pipeline_mr(project: Project, pipe: ProjectPipeline) -> Optional[ProjectMergeRequest]:
    m = re.match(r"refs/merge-requests/(\d+)/", pipe.ref)
    return project.mergerequests.get(int(m.group(1))) if m else None


def marge_owns(project: Project, pipe: ProjectPipeline, marge_user: str) -> bool:
    """Whether Marge still works on the MR of pipe"""
    # Marge unassigns itself when it gives up, but a retried job keeps the
    # pipeline running
    mr = pipeline_mr(project, pipe)
    return bool(mr) and any(a["username"] == marge_user for a in mr.assignees)


def marge_pipeline(project: Project, marge_user: str) -> Optional[ProjectPipeline]:
    """Newest active pipeline of an MR Marge works on, or None when Marge is idle"""
    for mp in project.pipelines.list(username=marge_user, order_by="id", sort="desc",
                                     per_page=10, get_all=False):
        if mp.status in ACTIVE and marge_owns(project, mp, marge_user):
            return mp
    return None


def describe(project: Project, pipe: ProjectPipeline) -> str:
    mr = pipeline_mr(project, pipe)
    if not mr:
        return f"pipeline {pipe.web_url} (ref {pipe.ref})"
    return f"!{mr.iid} \"{mr.title}\" {mr.web_url} pipeline {pipe.web_url}"


def infra_reason(job, pjob: ProjectJob) -> Optional[str]:
    """Why a failed job counts as an infra failure, or None"""
    if job.failure_reason in INFRA_REASONS:
        return f"failure_reason={job.failure_reason}"
    tail = pjob.trace().decode("utf-8", "replace").splitlines()[-300:]
    return next((line.strip()[:200] for line in reversed(tail) if NET_ERROR.search(line)), None)


class Retrier:
    def __init__(self, project: Project, max_retries: int, dry_run: bool,
                 owns: Optional[Callable[[ProjectPipeline], bool]] = None):
        self.project = project
        self.max_retries = max_retries
        self.dry_run = dry_run
        self.owns = owns     # whether a pipeline's jobs may still be retried
        self.seen = set()    # failed job ids already classified (unique across pipelines)
        self.retries = {}    # job name -> retries done in the current pipeline

    def check_jobs(self, pipe: ProjectPipeline) -> int:
        """Retry the infra-failed jobs not seen yet, and return how many were retried"""
        retried = 0
        owned = None
        # latest attempt of each job only; retried attempts are left out
        for j in pipe.jobs.list(scope=["failed"], get_all=True, per_page=100):
            if j.id in self.seen or j.allow_failure:
                continue
            self.seen.add(j.id)
            tag = f"{j.name} ({j.id})"
            n = self.retries.get(j.name, 0)
            if pipe.status == "canceled":
                log(f"FAILED {tag}: pipeline canceled, not retrying")
                continue
            if owned is None:
                owned = not self.owns or self.owns(pipe)
            if not owned:
                log(f"FAILED {tag}: MR dropped, not retrying")
                continue
            if self.max_retries and n >= self.max_retries:
                log(f"FAILED {tag}: {n} retries done, giving up")
                continue
            pjob = self.project.jobs.get(j.id, lazy=True)
            try:
                why = infra_reason(j, pjob)
            except Exception as e:
                log(f"FAILED {tag}: trace error {e}")
                continue
            if not why:
                log(f"FAILED {tag} reason={j.failure_reason}: not an infra failure, not retrying")
                continue
            if self.dry_run:
                log(f"WOULD RETRY {tag}: {why}")
                continue
            try:
                new = pjob.retry()
                self.retries[j.name] = n + 1
                retried += 1
                log(f"RETRIED {tag} -> {new['id']}: {why}")
            except Exception as e:
                log(f"RETRY ERROR {tag}: {e}")
        return retried

    def wait(self, pipe: Optional[ProjectPipeline], poll: int) -> None:
        """Sleep for poll seconds, retrying jobs at once if pipe stops running"""
        # the last running job to fail turns the pipeline failed at once, and
        # Marge gives up on the MR if it looks before the job is retried
        end = time.monotonic() + poll
        while pipe and time.monotonic() + FAST_POLL < end:
            time.sleep(FAST_POLL)
            try:
                pipe.refresh()
                if pipe.status not in ACTIVE:
                    self.check_jobs(pipe)
                    return
            except Exception as e:
                log(f"poll error: {e}")
        time.sleep(max(0.0, end - time.monotonic()))


def follow_marge(project: Project, retrier: Retrier, marge_user: str, poll: int) -> None:
    pipe = None
    while True:
        try:
            # the list entry carries the pipeline's current status, so no refresh is needed
            cur = marge_pipeline(project, marge_user)
            if (pipe and pipe.id) != (cur and cur.id):
                if pipe:
                    pipe.refresh()   # it left Marge's active list: read its final status
                    # the last job to fail turns the pipeline failed at once; a retry sets
                    # it running again, which saves it unless Marge has already moved on
                    if not cur and pipe.status == "failed" and retrier.check_jobs(pipe):
                        retrier.wait(pipe, poll)
                        continue
                    log(f"pipeline {pipe.id} {pipe.status}")
                if cur:
                    log(f"following {describe(project, cur)}")
                    retrier.retries.clear()
                else:
                    log(f"{marge_user} is idle, waiting for its next pipeline")
            pipe = cur
            if pipe:
                retrier.check_jobs(pipe)
        except Exception as e:
            log(f"poll error: {e}")
        retrier.wait(pipe, poll)


def watch_pipeline(pipe: ProjectPipeline, retrier: Retrier, poll: int) -> None:
    while True:
        try:
            pipe.refresh()
            if not retrier.check_jobs(pipe) and pipe.status not in ACTIVE:
                log(f"pipeline {pipe.id} {pipe.status}")
                return
        except Exception as e:
            log(f"poll error: {e}")
        retrier.wait(pipe, poll)


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("pipeline_url", nargs="?", help="watch this pipeline until it finishes")
    mode.add_argument("--follow-marge", action="store_true",
                      help="watch Marge's current pipeline and move on with it to each next MR")
    mode.add_argument("--current-marge", action="store_true",
                      help="print the MR and pipeline Marge is processing, then exit")
    parser.add_argument("--marge-user", default="marge-bot",
                        help="Marge's user name (default: marge-bot)")
    parser.add_argument("--project", default="mesa/mesa",
                        help="project path when no pipeline URL is given (default: mesa/mesa)")
    parser.add_argument("--token", metavar="token", type=str, default=get_token_from_default_dir(),
                        help="force GitLab token, otherwise it's read from ~/.config/gitlab-token")
    parser.add_argument("--poll", type=int, default=20, help="seconds between polls (default: 20)")
    parser.add_argument("--max-retries", type=int, default=0,
                        help="retries per job name and pipeline, 0 = unlimited (default)")
    parser.add_argument("--dry-run", action="store_true",
                        help="classify failures but retry nothing")
    return parser.parse_args()


def main() -> None:
    args = parse_args()
    logging.basicConfig(format="%(asctime)s %(message)s", datefmt="%H:%M:%S", level=logging.INFO)
    server_url = (get_server_and_project_from_url(args.pipeline_url)[0]
                  if args.pipeline_url else GITLAB_URL)
    gl = get_gitlab(read_token(args.token), server_url)

    if args.pipeline_url:
        pipe, project = get_gitlab_pipeline_from_url(gl, args.pipeline_url, server_url)
    else:
        project = get_gitlab_project(gl, args.project)

    if args.current_marge:
        pipe = marge_pipeline(project, args.marge_user)
        print(describe(project, pipe) if pipe else f"{args.marge_user} has no active pipeline")
        return

    owns = (lambda p: marge_owns(project, p, args.marge_user)) if args.follow_marge else None
    retrier = Retrier(project, args.max_retries, args.dry_run, owns)
    if args.follow_marge:
        follow_marge(project, retrier, args.marge_user, args.poll)
    else:
        watch_pipeline(pipe, retrier, args.poll)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
