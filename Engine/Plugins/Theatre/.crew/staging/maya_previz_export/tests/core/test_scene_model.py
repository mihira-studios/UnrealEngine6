from maya_previz_export.core.scene_model import SnapshotBuilder


def test_builder_defaults_and_overrides_matrix_unit():
    assert SnapshotBuilder().add_transform("|a").build().matrix_linear_unit == "cm"
    b = SnapshotBuilder(linear_unit="m", matrix_linear_unit="m").add_transform("|a").build()
    assert (b.linear_unit, b.matrix_linear_unit) == ("m", "m")
