import subprocess
from pathlib import Path

import pytest
import pytest_mock

from . import rb


class TestFindPerson:
    @pytest.mark.parametrize(
        ("query", "expected_email"),
        [
            ("gfxstrand", "faith.ekstrand@collabora.com"),
            ("briano", "ivan.briano@intel.com"),
        ],
    )
    def test_known_person_by_nick(self, query: str, expected_email: str) -> None:
        person = rb.find_person(query)

        assert person is not None
        assert person.email == expected_email

    @pytest.mark.parametrize(
        ("query", "expected_email"),
        [
            ("Faith", "faith.ekstrand@collabora.com"),
            ("faith", "faith.ekstrand@collabora.com"),
        ],
    )
    def test_known_person_by_first_name(self, query: str, expected_email: str) -> None:
        person = rb.find_person(query)

        assert person is not None
        assert person.email == expected_email

    @pytest.mark.parametrize(
        ("query", "expected_email"),
        [
            ("schurmann", "daniel@schuermann.dev"),
            ("Schürmann", "daniel@schuermann.dev"),
        ],
    )
    def test_known_person_by_last_name(self, query: str, expected_email: str) -> None:
        person = rb.find_person(query)

        assert person is not None
        assert person.email == expected_email


def test_people_csv_is_valid() -> None:
    people = rb.load_people()

    assert people
    assert all(
        person.full_name.strip() and person.email.strip() and person.nickname.strip()
        for person in people
    )
    assert len({person.email for person in people}) == len(people)
    assert len({person.nickname for person in people}) == len(people)


class TestApplyTrailors:
    @pytest.mark.parametrize(
        ("mode", "trailer_name"),
        [
            (rb.Mode.ACK, "Acked-by"),
            (rb.Mode.TEST, "Tested-by"),
            (rb.Mode.REVIEW, "Reviewed-by"),
        ],
    )
    def test_applies_trailer_in_temporary_git_repo(
        self,
        tmp_path: Path,
        capfd: pytest.CaptureFixture[str],
        mocker: pytest_mock.MockerFixture,
        monkeypatch: pytest.MonkeyPatch,
        mode: rb.Mode,
        trailer_name: str,
    ) -> None:
        mocker.patch.dict(
            "os.environ",
            {
                "GIT_AUTHOR_NAME": "Test User",
                "GIT_AUTHOR_EMAIL": "test@example.com",
            },
        )
        subprocess.run(["git", "init", "--quiet"], cwd=tmp_path, check=True)
        (tmp_path / "file.txt").write_text("initial content\n")
        subprocess.run(["git", "add", "file.txt"], cwd=tmp_path, check=True)
        subprocess.run(
            ["git", "commit", "--quiet", "-m", "Initial commit"],
            cwd=tmp_path,
            check=True,
        )

        # Need to change the current working directory to the temporary git
        # repository, otherwise we'll modify the mesa repo instead of the test
        # repo.
        monkeypatch.chdir(tmp_path)
        person = rb.Person(
            full_name="Test Reviewer",
            email="reviewer@example.com",
            nickname="reviewer",
        )
        mocker.patch.object(rb, "find_person", return_value=person)
        args = rb.Arguments(
            person=["reviewer"], mode=mode, dry_run=False, rebase=None
        )

        assert rb._apply_trailers(args) == 0

        commit_message = subprocess.run(
            ["git", "show", "-s", "--format=%B", "HEAD"],
            check=True,
            capture_output=True,
            text=True,
        ).stdout
        expected_trailer = f"{trailer_name}: Test Reviewer <reviewer@example.com>"
        assert expected_trailer in commit_message

        capfd.readouterr()
        dry_run_args = rb.Arguments(
            person=["reviewer"], mode=mode, dry_run=True, rebase=None
        )
        assert rb._apply_trailers(dry_run_args) == 0
        assert capfd.readouterr().out == f"{expected_trailer}\n"
