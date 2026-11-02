"""Fixture cho test_offline.py khi chạy bằng pytest (giống phần __main__ của file đó)."""

import pytest

from offline import data, features


@pytest.fixture(scope="session")
def full():
    return features.load_full()


@pytest.fixture(scope="session")
def df(full):
    return data.aligned(full)
