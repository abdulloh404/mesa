# SPDX-License-Identifier: MIT

import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from unittest.mock import patch

import pytest
import requests

import gitlab_common


class StallOnceHandler(BaseHTTPRequestHandler):
    requests = []

    def do_GET(self):
        self.requests.append(self.path)
        if len(self.requests) == 1:
            time.sleep(1)
        body = b'{"id": 1}'
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        self.requests.append(self.path)
        time.sleep(1)

    def log_message(self, *args):
        pass


@pytest.fixture
def gl():
    StallOnceHandler.requests = []
    server = ThreadingHTTPServer(("127.0.0.1", 0), StallOnceHandler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    with patch("gitlab_common.GITLAB_TIMEOUT", 0.2):
        yield gitlab_common.get_gitlab(None, f"http://127.0.0.1:{server.server_address[1]}")
    server.shutdown()


def test_stalled_get_is_retried(gl):
    assert gl.http_get("/projects/1") == {"id": 1}
    assert len(StallOnceHandler.requests) == 2


def test_stalled_post_is_not_retried(gl):
    with pytest.raises(requests.exceptions.ReadTimeout):
        gl.http_post("/projects/1/jobs/1/retry")
    assert len(StallOnceHandler.requests) == 1
