import math

import pytest

from maya_previz_export.core import units


def test_factor_table_has_all_eight_tokens():
    assert units.LINEAR_UNIT_TO_METRES == {
        "mm": 0.001, "cm": 0.01, "m": 1.0, "km": 1000.0,
        "in": 0.0254, "ft": 0.3048, "yd": 0.9144, "mi": 1609.344,
    }


def test_zup_point():
    assert units.zup_to_yup_point((1, 2, 3)) == (1, 3, -2)


def test_zup_matrix_agrees_with_point_map():
    # translation-only matrix: the translation row must map like a point
    m = units.compose((1.0, 2.0, 3.0), (1.0, 0.0, 0.0, 0.0), (1.0, 1.0, 1.0))
    out = units.zup_to_yup_matrix(m)
    assert out[12:15] == pytest.approx((1.0, 3.0, -2.0))


def test_zup_matrix_conjugation_of_rotation():
    # A 90 deg rotation about Z-up's up axis must become a rotation about Y in Y-up space.
    s = math.sqrt(0.5)
    m = units.compose((0, 0, 0), (s, 0.0, 0.0, s), (1, 1, 1))  # 90 deg about Z
    d = units.decompose(units.zup_to_yup_matrix(m))
    assert d.orient[0] == pytest.approx(s)
    assert d.orient[2] == pytest.approx(s)  # y component
    assert d.orient[1] == pytest.approx(0.0, abs=1e-12)
    assert d.orient[3] == pytest.approx(0.0, abs=1e-12)


def test_zup_matrix_point_consistency():
    m = units.compose((5.0, -2.0, 7.0), (0.5, 0.5, 0.5, 0.5), (2.0, 3.0, 4.0))
    p = (1.0, 2.0, 3.0)

    def apply(mat, q):
        return tuple(sum(q[i] * mat[i * 4 + j] for i in range(3)) + mat[12 + j] for j in range(3))

    expected = units.zup_to_yup_point(apply(m, p))
    got = apply(units.zup_to_yup_matrix(m), units.zup_to_yup_point(p))
    assert got == pytest.approx(expected)


@pytest.mark.parametrize("scale", [(1, 1, 1), (2, 3, 4), (-2, 3, 4), (2, -3, 4), (2, 3, -4), (-1, -1, -1)])
@pytest.mark.parametrize("q", [(1, 0, 0, 0), (0.5, 0.5, 0.5, 0.5), (0, 1, 0, 0), (0, 0, 0, 1), (0.1, -0.7, 0.3, 0.64)])
def test_decompose_compose_roundtrip(scale, q):
    n = math.sqrt(sum(c * c for c in q))
    q = tuple(c / n for c in q)
    if q[0] < 0:
        q = tuple(-c for c in q)
    m = units.compose((1.5, -2.5, 3.5), q, scale)
    d = units.decompose(m)
    assert d.shear == pytest.approx(0.0, abs=1e-9)
    assert d.translate == pytest.approx((1.5, -2.5, 3.5))
    back = units.compose(d.translate, d.orient, d.scale)
    assert back == pytest.approx(m, abs=1e-9)
    assert sum(c * c for c in d.orient) == pytest.approx(1.0)
    det_neg = scale[0] * scale[1] * scale[2] < 0
    assert d.has_negative_scale == det_neg


def test_negative_determinant_negates_one_axis():
    d = units.decompose(units.compose((0, 0, 0), (1, 0, 0, 0), (1, 1, -1)))
    assert d.has_negative_scale
    assert sorted(d.scale)[0] < 0 and d.orient[0] >= 0


def test_shear_flagged():
    m = (1, 0, 0, 0,
         0.5, 1, 0, 0,  # y row leans toward x
         0, 0, 1, 0,
         0, 0, 0, 1)
    assert units.decompose(m).shear > 0.4


def test_pure_scale_and_rotation_have_no_shear():
    assert units.decompose(units.compose((0, 0, 0), (0.5, 0.5, 0.5, 0.5), (2, 3, 4))).shear < 1e-12


def test_zero_scale_does_not_raise():
    d = units.decompose(units.compose((0, 0, 0), (1, 0, 0, 0), (0, 1, 1)))
    assert d.scale[0] == 0


def test_bad_matrix_length():
    with pytest.raises(ValueError):
        units.decompose((1.0,) * 15)


def test_lens():
    assert units.mm_to_usd_lens(35) == pytest.approx(0.35)
    assert units.mm_to_usd_lens(35, 0.01) == pytest.approx(35.0)


def test_inches_to_mm():
    assert units.inches_to_mm(1.0) == pytest.approx(25.4)


def test_zup_matrix_scale_is_axis_permuted():
    m = units.compose((0, 0, 0), (1.0, 0.0, 0.0, 0.0), (1.0, 2.0, 3.0))
    d = units.decompose(units.zup_to_yup_matrix(m))
    assert d.scale == pytest.approx((1.0, 3.0, 2.0), abs=1e-9)


# Maya Z-up camera looking along +Y, up +Z: rows x=(1,0,0), y=(0,0,1), z=(0,-1,0).
_ZUP_CAM = (
    1.0, 0.0, 0.0, 0.0,
    0.0, 0.0, 1.0, 0.0,
    0.0, -1.0, 0.0, 0.0,
    5.0, 6.0, 7.0, 1.0,
)


def _fwd_up(m):
    return tuple(-v for v in m[8:11]), tuple(m[4:7])


def test_world_side_camera_keeps_local_frame_semantics():
    m = units.zup_to_yup_world_matrix(_ZUP_CAM)
    fwd, up = _fwd_up(m)
    assert fwd == pytest.approx((0.0, 0.0, -1.0), abs=1e-9)  # world +Y (Z-up) -> (x,z,-y) = (0,0,-1)
    assert up == pytest.approx((0.0, 1.0, 0.0), abs=1e-9)
    assert m[12:15] == pytest.approx(units.zup_to_yup_point((5.0, 6.0, 7.0)))


def test_conjugated_matrix_is_wrong_for_a_camera():
    fwd, up = _fwd_up(units.zup_to_yup_matrix(_ZUP_CAM))
    assert not (fwd == pytest.approx((0.0, 0.0, -1.0), abs=1e-9)
                and up == pytest.approx((0.0, 1.0, 0.0), abs=1e-9))


def test_matrix_translation_metres_uses_given_unit():
    m = units.compose((200.0, 0.0, 100.0), (1.0, 0.0, 0.0, 0.0), (1, 1, 1))
    assert units.matrix_translation_metres(m, "cm") == pytest.approx((2.0, 0.0, 1.0))
    assert units.matrix_translation_metres(m, "m") == pytest.approx((200.0, 0.0, 100.0))
