"""Unit and transform math. Pure Python, no numpy.

Conventions (read these before touching anything):
  * Matrices are 16 floats, ROW-MAJOR, Maya convention: row-vector math p' = p * M,
    basis vectors are rows 0..2, translation is elements 12, 13, 14.
  * Maya and USD are both right-handed: NO handedness flip anywhere here.
  * Theatre target is Y-up, metersPerUnit 1.
"""
from __future__ import annotations

import math
from dataclasses import dataclass

Vec3 = tuple[float, float, float]
Quat = tuple[float, float, float, float]  # (w, x, y, z), unit
Matrix16 = tuple[float, ...]

# Metres per one Maya linear unit, for all 8 tokens cmds.currentUnit(q=True, linear=True) returns.
LINEAR_UNIT_TO_METRES: dict[str, float] = {
    "mm": 0.001,
    "cm": 0.01,
    "m": 1.0,
    "km": 1000.0,
    "in": 0.0254,
    "ft": 0.3048,
    "yd": 0.9144,
    "mi": 1609.344,
}

IDENTITY: Matrix16 = (
    1.0, 0.0, 0.0, 0.0,
    0.0, 1.0, 0.0, 0.0,
    0.0, 0.0, 1.0, 0.0,
    0.0, 0.0, 0.0, 1.0,
)

# Rotation of -90 degrees about X, as a row-vector matrix (p_yup = p_zup * R).
# Row i is the image of basis vector i: x->(1,0,0), y->(0,0,-1), z->(0,1,0), i.e. (x,y,z)->(x,z,-y).
_R = (
    (1.0, 0.0, 0.0),
    (0.0, 0.0, -1.0),
    (0.0, 1.0, 0.0),
)
_R_INV = tuple(tuple(_R[j][i] for j in range(3)) for i in range(3))  # orthonormal: transpose


def zup_to_yup_point(p: Vec3) -> Vec3:
    """Z-up point -> Y-up point: (x, y, z) -> (x, z, -y). Rotation of -90 deg about X.

    A Maya Z-up (1, 2, 3) becomes (1, 3, -2). Pure rotation, so it is also valid for directions.
    """
    x, y, z = p
    return (x, z, -y)


def _m4(m: Matrix16) -> list[list[float]]:
    if len(m) != 16:
        raise ValueError(f"matrix must have 16 elements, got {len(m)}")
    return [[float(m[r * 4 + c]) for c in range(4)] for r in range(4)]


def _flat(rows: list[list[float]]) -> Matrix16:
    return tuple(v for row in rows for v in row)


def _mul4(a: list[list[float]], b: list[list[float]]) -> list[list[float]]:
    return [[sum(a[i][k] * b[k][j] for k in range(4)) for j in range(4)] for i in range(4)]


def _embed(r3: tuple[tuple[float, ...], ...]) -> list[list[float]]:
    out = [[0.0] * 4 for _ in range(4)]
    for i in range(3):
        for j in range(3):
            out[i][j] = r3[i][j]
    out[3][3] = 1.0
    return out


# Which of the two the package writer uses for ASSETS is part of the pending package-format
# decision (doc 120 decision a). Cameras must use zup_to_yup_world_matrix regardless.
def zup_to_yup_matrix(m: Matrix16) -> Matrix16:
    """Re-express a Z-up local matrix in Y-up: M' = R^-1 * M * R (row-vector convention).

    Applies ONLY when the node's local-space content (geometry) is also re-expressed in Y-up, so
    the local frame is rotated too. WRONG for cameras: use zup_to_yup_world_matrix instead.

    Derivation: points map p_y = p_z R. A transform p_z' = p_z M therefore acts on Y-up points as
    p_y' = p_y R^-1 M R. Conjugation also rotates the translation row, matching the point map.
    """
    return _flat(_mul4(_mul4(_embed(_R_INV), _m4(m)), _embed(_R)))


def zup_to_yup_world_matrix(m: Matrix16) -> Matrix16:
    """World-side only Z-up -> Y-up: M' = M * R (row-vector convention).

    Use for nodes whose LOCAL frame has a fixed meaning that must not be re-expressed, above all
    cameras (look down local -Z, local +Y up, in Maya and USD alike). Only the world the node sits
    in changes; the node's local axes keep their meaning.
    """
    return _flat(_mul4(_m4(m), _embed(_R)))


def _dot(a: Vec3, b: Vec3) -> float:
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _len(a: Vec3) -> float:
    return math.sqrt(_dot(a, a))


def _sub(a: Vec3, b: Vec3) -> Vec3:
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def _scale(a: Vec3, s: float) -> Vec3:
    return (a[0] * s, a[1] * s, a[2] * s)


def _cross(a: Vec3, b: Vec3) -> Vec3:
    return (
        a[1] * b[2] - a[2] * b[1],
        a[2] * b[0] - a[0] * b[2],
        a[0] * b[1] - a[1] * b[0],
    )


@dataclass(frozen=True)
class Decomposed:
    translate: Vec3
    orient: Quat  # (w, x, y, z), unit, w >= 0
    scale: Vec3  # x is negative when the basis is mirrored
    shear: float  # max |cos(angle)| between any two basis rows; 0 = orthogonal
    has_negative_scale: bool


def _quat_from_axes(ex: Vec3, ey: Vec3, ez: Vec3) -> Quat:
    # Rows ex,ey,ez are the images of the X,Y,Z basis vectors under the rotation (row-vector
    # convention), i.e. the columns of the active rotation matrix r[i][j] = row_j[i].
    r = ((ex[0], ey[0], ez[0]), (ex[1], ey[1], ez[1]), (ex[2], ey[2], ez[2]))
    tr = r[0][0] + r[1][1] + r[2][2]
    if tr > 0:
        s = math.sqrt(tr + 1.0) * 2
        w, x, y, z = 0.25 * s, (r[2][1] - r[1][2]) / s, (r[0][2] - r[2][0]) / s, (r[1][0] - r[0][1]) / s
    elif r[0][0] > r[1][1] and r[0][0] > r[2][2]:
        s = math.sqrt(1.0 + r[0][0] - r[1][1] - r[2][2]) * 2
        w, x, y, z = (r[2][1] - r[1][2]) / s, 0.25 * s, (r[0][1] + r[1][0]) / s, (r[0][2] + r[2][0]) / s
    elif r[1][1] > r[2][2]:
        s = math.sqrt(1.0 + r[1][1] - r[0][0] - r[2][2]) * 2
        w, x, y, z = (r[0][2] - r[2][0]) / s, (r[0][1] + r[1][0]) / s, 0.25 * s, (r[1][2] + r[2][1]) / s
    else:
        s = math.sqrt(1.0 + r[2][2] - r[0][0] - r[1][1]) * 2
        w, x, y, z = (r[1][0] - r[0][1]) / s, (r[0][2] + r[2][0]) / s, (r[1][2] + r[2][1]) / s, 0.25 * s
    n = math.sqrt(w * w + x * x + y * y + z * z)
    w, x, y, z = w / n, x / n, y / n, z / n
    if w < 0:  # q and -q are the same rotation; canonicalise
        w, x, y, z = -w, -x, -y, -z
    return (w, x, y, z)


def _axes_from_quat(q: Quat) -> tuple[Vec3, Vec3, Vec3]:
    w, x, y, z = q
    n = math.sqrt(w * w + x * x + y * y + z * z)
    w, x, y, z = w / n, x / n, y / n, z / n
    r = (
        (1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)),
        (2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)),
        (2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)),
    )
    # columns of r are the basis rows
    return (
        (r[0][0], r[1][0], r[2][0]),
        (r[0][1], r[1][1], r[2][1]),
        (r[0][2], r[1][2], r[2][2]),
    )


def decompose(m: Matrix16) -> Decomposed:
    """Split a row-major Maya matrix into translate / orient / scale plus a shear measure.

    Gram-Schmidt on the basis rows, x first: x keeps its direction, y is made orthogonal to x,
    z is the right-handed completion. `shear` is measured on the ORIGINAL rows as the largest
    |cosine| between any pair (dimensionless: 0 for an orthogonal basis). A negative determinant
    (mirror) is absorbed by negating the x scale and x axis, so the rotation is always proper.
    A zero-length basis row falls back to a world axis with scale 0 (no exception).
    """
    a = _m4(m)
    rows: list[Vec3] = [(a[i][0], a[i][1], a[i][2]) for i in range(3)]
    translate: Vec3 = (a[3][0], a[3][1], a[3][2])
    eps = 1e-12
    lens = [_len(r) for r in rows]
    unit = [(_scale(r, 1.0 / ln) if ln > eps else None) for r, ln in zip(rows, lens)]

    shear = 0.0
    for i, j in ((0, 1), (0, 2), (1, 2)):
        ui, uj = unit[i], unit[j]
        if ui is not None and uj is not None:
            shear = max(shear, abs(_dot(ui, uj)))

    world: tuple[Vec3, Vec3, Vec3] = ((1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0))
    ex: Vec3 = unit[0] if unit[0] is not None else world[0]
    ey_raw: Vec3 = rows[1] if lens[1] > eps else world[1]
    ey_raw = _sub(ey_raw, _scale(ex, _dot(ey_raw, ex)))
    if _len(ey_raw) <= eps:
        ey_raw = _cross(ex, world[0] if abs(ex[0]) < 0.9 else world[1])
    ey = _scale(ey_raw, 1.0 / _len(ey_raw))
    ez = _cross(ex, ey)  # right-handed completion

    sx, sy, sz = lens
    if lens[2] > eps and _dot(rows[2], ez) < 0:
        # Mirrored basis (det < 0). Row0 = sx*ex is preserved by flipping both; ez follows ex.
        sx = -sx
        ex = _scale(ex, -1.0)
        ez = _cross(ex, ey)
    has_neg = sx < 0
    return Decomposed(translate, _quat_from_axes(ex, ey, ez), (sx, sy, sz), shear, has_neg)


def compose(translate: Vec3, orient: Quat, scale: Vec3) -> Matrix16:
    """Inverse of `decompose` for shear-free matrices: rows = scale_i * axis_i, translation row."""
    ex, ey, ez = _axes_from_quat(orient)
    rows = [_scale(ex, scale[0]), _scale(ey, scale[1]), _scale(ez, scale[2])]
    return (
        rows[0][0], rows[0][1], rows[0][2], 0.0,
        rows[1][0], rows[1][1], rows[1][2], 0.0,
        rows[2][0], rows[2][1], rows[2][2], 0.0,
        float(translate[0]), float(translate[1]), float(translate[2]), 1.0,
    )


def matrix_translation_metres(m: Matrix16, matrix_linear_unit: str) -> Vec3:
    """Matrix translation in metres. Pass SceneSnapshot.matrix_linear_unit, never linear_unit."""
    f = LINEAR_UNIT_TO_METRES[matrix_linear_unit]
    return (m[12] * f, m[13] * f, m[14] * f)


def mm_to_usd_lens(mm: float, meters_per_unit: float = 1.0) -> float:
    """Lens mm -> USD lens value.

    USD camera lens/aperture values are tenths of a scene unit; Theatre stores a 35 mm lens as
    0.35 at metersPerUnit 1. mm / (metersPerUnit * 100): 35 / (1 * 100) = 0.35.
    """
    return mm / (meters_per_unit * 100.0)


def inches_to_mm(x: float) -> float:
    """Maya stores camera film aperture in inches; 1 in = 25.4 mm."""
    return x * 25.4
