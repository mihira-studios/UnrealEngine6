from __future__ import annotations

import hashlib
from typing import Protocol, runtime_checkable

import numpy as np


@runtime_checkable
class Embedder(Protocol):
    embedding_model: str
    embedding_version: str
    embedding_dim: int

    def embed(self, text: str) -> list[float]: ...

    def embed_batch(self, texts: list[str]) -> list[list[float]]: ...


class HashEmbedder:
    """
    Deterministic hash-based embedder.  No ML dependencies.
    Produces a reproducible unit-norm vector from SHA-256 of the input text.
    Suitable for testing and as a structural fallback; not semantically meaningful.
    """

    embedding_model = "hash-sha256"
    embedding_version = "1"
    embedding_dim = 128

    def embed(self, text: str) -> list[float]:
        if not text:
            return [0.0] * self.embedding_dim
        seed = int(hashlib.sha256(text.encode("utf-8")).hexdigest(), 16) % (2 ** 32)
        rng = np.random.RandomState(seed)
        vec = rng.randn(self.embedding_dim).astype(np.float32)
        norm = float(np.linalg.norm(vec))
        if norm > 0:
            vec = (vec / norm)
        return vec.tolist()

    def embed_batch(self, texts: list[str]) -> list[list[float]]:
        return [self.embed(t) for t in texts]


class SentenceTransformersEmbedder:
    """
    Embedding via sentence-transformers.  Requires:
        pip install sentence-transformers
    """

    def __init__(self, model_name: str = "all-MiniLM-L6-v2") -> None:
        try:
            from sentence_transformers import SentenceTransformer
        except ImportError as exc:
            raise ImportError(
                "sentence-transformers is required for SentenceTransformersEmbedder. "
                "Install with: pip install sentence-transformers"
            ) from exc
        self._model = SentenceTransformer(model_name)
        self.embedding_model = model_name
        self.embedding_version = "1"
        self.embedding_dim: int = self._model.get_sentence_embedding_dimension()

    def embed(self, text: str) -> list[float]:
        return self._model.encode([text], normalize_embeddings=True)[0].tolist()

    def embed_batch(self, texts: list[str]) -> list[list[float]]:
        return self._model.encode(texts, normalize_embeddings=True).tolist()
