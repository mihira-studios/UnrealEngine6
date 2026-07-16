from __future__ import annotations

import pytest

from agents.episode_embedder import Embedder, HashEmbedder


def test_protocol_satisfied():
    embedder = HashEmbedder()
    assert isinstance(embedder, Embedder)


def test_stable_metadata():
    e = HashEmbedder()
    assert e.embedding_model == "hash-sha256"
    assert e.embedding_version == "1"
    assert e.embedding_dim == 128


def test_embed_returns_correct_dim():
    e = HashEmbedder()
    vec = e.embed("camera placement on actor")
    assert len(vec) == 128


def test_embed_is_deterministic():
    e = HashEmbedder()
    text = "position the key light at 45 degrees"
    assert e.embed(text) == e.embed(text)


def test_embed_different_texts_differ():
    e = HashEmbedder()
    v1 = e.embed("camera left")
    v2 = e.embed("camera right")
    assert v1 != v2


def test_embed_unit_norm():
    import math
    e = HashEmbedder()
    vec = e.embed("some arbitrary text")
    norm = math.sqrt(sum(x * x for x in vec))
    assert abs(norm - 1.0) < 1e-5


def test_embed_empty_string_returns_zeros():
    e = HashEmbedder()
    vec = e.embed("")
    assert vec == [0.0] * 128


def test_embed_batch_order_matches_input():
    e = HashEmbedder()
    texts = ["alpha", "beta", "gamma", "delta"]
    batch = e.embed_batch(texts)
    assert len(batch) == len(texts)
    for i, text in enumerate(texts):
        assert batch[i] == e.embed(text), f"Mismatch at index {i} for {text!r}"


def test_embed_batch_single_element():
    e = HashEmbedder()
    batch = e.embed_batch(["solo"])
    assert len(batch) == 1
    assert batch[0] == e.embed("solo")


def test_embed_batch_empty():
    e = HashEmbedder()
    batch = e.embed_batch([])
    assert batch == []
