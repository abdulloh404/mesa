import pytest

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
