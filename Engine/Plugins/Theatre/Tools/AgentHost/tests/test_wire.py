from theatre_mcp import wire


def test_quatf_ref_is_stamped():
    schema = {
        "type": "object",
        "properties": {
            "stage_path": {"type": "string"},
            "rotation": {"$ref": "#/$defs/Quatf"},
        },
    }
    rules = wire.build_rules(schema)
    out = wire.apply(
        {"stage_path": "/tmp/x.usda", "rotation": {"w": 1, "x": 0, "y": 0, "z": 0}},
        rules,
    )
    assert out["rotation"] == {"__type__": "quatf", "w": 1, "x": 0, "y": 0, "z": 0}
    assert out["stage_path"] == "/tmp/x.usda"


def test_plain_array_location_is_passthrough():
    schema = {"type": "object", "properties": {"location": {"type": "array"}}}
    rules = wire.build_rules(schema)
    assert rules == []
    out = wire.apply({"location": [1, 2, 3]}, rules)
    assert out == {"location": [1, 2, 3]}


def test_existing_type_envelope_is_not_doubled():
    rules = [wire.StampRule(arg_name="rotation", pxr_type="quatf")]
    out = wire.apply(
        {"rotation": {"__type__": "quatf", "w": 1, "x": 0, "y": 0, "z": 0}},
        rules,
    )
    # Already stamped — leave it alone
    assert out["rotation"]["__type__"] == "quatf"


def test_oneof_quatf_is_stamped():
    schema = {
        "type": "object",
        "properties": {
            "rotate": {"oneOf": [{"$ref": "#/$defs/Quatf"}, {"type": "null"}]},
        },
    }
    rules = wire.build_rules(schema)
    assert rules == [wire.StampRule(arg_name="rotate", pxr_type="quatf")]
