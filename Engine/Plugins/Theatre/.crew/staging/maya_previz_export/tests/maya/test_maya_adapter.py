import unittest

from maya import cmds

from maya_previz_export.core import checker, structure
from maya_previz_export.maya_adapter import context_node, groups, selection, snapshot

SCOPE = "sc_01"


def new_scene():
    cmds.file(new=True, force=True)


def all_nodes():
    return set(cmds.ls(long=True) or [])


class SnapshotTests(unittest.TestCase):
    def setUp(self):
        new_scene()

    def test_snapshot_of_built_scene(self):
        groups.create_role_groups(SCOPE)
        cube = cmds.polyCube(name="chair_01")[0]
        cmds.parent(cube, "|world|sc_01|prp")
        cmds.setAttr("|world|sc_01|prp|chair_01.translate", 1, 2, 3)
        cmds.select(clear=True)
        j = cmds.joint(name="pelvis")
        cmds.parent(j, "|world|sc_01|chr")
        cmds.group(empty=True, name="stray")
        snap = snapshot.build_snapshot()

        self.assertIn("|world", snap.top_level)
        self.assertIn("|persp", snap.top_level)
        self.assertTrue(snap.nodes["|persp"].is_startup_camera)
        self.assertEqual(snap.nodes["|persp"].shape_types, ("camera",))
        chair = snap.nodes["|world|sc_01|prp|chair_01"]
        self.assertEqual(chair.shape_types, ("mesh",))
        self.assertEqual(chair.local_matrix[12:15], (1.0, 2.0, 3.0))
        self.assertEqual(chair.instance_count, 1)
        self.assertFalse(chair.is_referenced)
        self.assertEqual(snap.nodes["|world|sc_01|chr|pelvis"].node_type, "joint")
        self.assertEqual(snap.nodes["|world|sc_01"].children,
                         tuple("|world|sc_01|" + r for r in structure.ROLES))
        self.assertIn("|stray", snap.top_level)
        self.assertEqual(snap.linear_unit, "cm")
        self.assertEqual(snap.up_axis, "y")

    def test_matrix_unit_is_internal_cm_with_metres_ui(self):
        cmds.currentUnit(linear="m")
        t = cmds.group(empty=True, name="metre_probe")
        cmds.setAttr(t + ".translateX", 2)  # UI units: 2 m
        self.assertEqual(cmds.getAttr(t + ".translateX"), 2.0)
        measured = cmds.getAttr(t + ".matrix")[12]
        self.assertAlmostEqual(measured, 200.0)  # matrix is internal cm, not UI metres
        snap = snapshot.build_snapshot()
        self.assertEqual(snap.linear_unit, "m")
        self.assertEqual(snap.matrix_linear_unit, "cm")
        self.assertAlmostEqual(snap.nodes["|metre_probe"].local_matrix[12], measured)

    def test_snapshot_feeds_checker_clean_for_minimal_scene(self):
        groups.create_role_groups(SCOPE)
        cube = cmds.polyCube(name="chair_01")[0]
        cmds.parent(cube, "|world|sc_01|prp")
        report = checker.run_checks(snapshot.build_snapshot(), manny_reference=())
        ids = {f.rule_id for f in report.findings}
        self.assertNotIn("WORLD_MISSING", ids)
        self.assertNotIn("STRUCTURAL_TRANSFORM", ids)
        self.assertNotIn("OUTSIDE_WORLD", ids)  # startup cameras excluded

    def test_instance_count(self):
        groups.create_role_groups(SCOPE)
        cube = cmds.polyCube(name="a")[0]
        cmds.parent(cube, "|world|sc_01|prp")
        cmds.instance("|world|sc_01|prp|a", name="b")
        snap = snapshot.build_snapshot()
        self.assertGreater(snap.nodes["|world|sc_01|prp|a"].instance_count, 1)


class GroupTests(unittest.TestCase):
    def setUp(self):
        new_scene()

    def test_empty_scene_creates_seven_transforms(self):
        before = all_nodes()
        created = groups.create_role_groups(SCOPE)
        self.assertEqual(created, ["|world", "|world|sc_01"] + [f"|world|sc_01|{r}" for r in structure.ROLES])
        self.assertEqual(len(created), 7)
        new = all_nodes() - before
        self.assertEqual(new, set(created))
        for p in created:
            self.assertEqual(cmds.nodeType(p), "transform")

    def test_idempotent(self):
        groups.create_role_groups(SCOPE)
        before = all_nodes()
        self.assertEqual(groups.create_role_groups(SCOPE), [])
        self.assertEqual(all_nodes(), before)

    def test_creates_only_missing(self):
        cmds.createNode("transform", name="world", skipSelect=True)
        created = groups.create_role_groups(SCOPE)
        self.assertEqual(len(created), 6)
        self.assertNotIn("|world", created)

    def test_refuses_preexisting_mesh_named_prp_and_creates_nothing(self):
        cmds.createNode("transform", name="world", skipSelect=True)
        cmds.createNode("transform", name="sc_01", parent="|world", skipSelect=True)
        cube = cmds.polyCube(name="prp")[0]
        cmds.parent(cube, "|world|sc_01")
        before = all_nodes()
        with self.assertRaises(groups.GroupCreationError):
            groups.create_role_groups(SCOPE)
        self.assertEqual(all_nodes(), before)

    def test_refuses_second_scope(self):
        cmds.createNode("transform", name="world", skipSelect=True)
        cmds.createNode("transform", name="other_scope", parent="|world", skipSelect=True)
        before = all_nodes()
        with self.assertRaises(groups.GroupCreationError):
            groups.create_role_groups(SCOPE)
        self.assertEqual(all_nodes(), before)

    def test_refuses_bad_scope_name(self):
        before = all_nodes()
        for bad in ("sc-01", "1sc", "ns:sc", ""):
            with self.assertRaises(groups.GroupCreationError):
                groups.create_role_groups(bad)
        self.assertEqual(all_nodes(), before)

    def test_artist_nodes_untouched(self):
        cube = cmds.polyCube(name="artistCube")[0]
        cmds.setAttr(cube + ".translate", 4, 5, 6)
        grp = cmds.group(empty=True, name="artistGroup")
        before = all_nodes()
        created = groups.create_role_groups(SCOPE)
        self.assertEqual(all_nodes() - set(created), before)
        self.assertEqual(cmds.getAttr("|artistCube.translate")[0], (4.0, 5.0, 6.0))
        self.assertIsNone(cmds.listRelatives("|artistCube", parent=True))
        self.assertIsNone(cmds.listRelatives(grp, parent=True))

    def test_one_undo_chunk(self):
        before = all_nodes()
        cmds.undoInfo(state=True)
        groups.create_role_groups(SCOPE)
        cmds.undo()
        self.assertEqual(all_nodes(), before)


class SelectionTests(unittest.TestCase):
    def setUp(self):
        new_scene()

    def test_select_finding_skips_vanished(self):
        from maya_previz_export.core.findings import Finding, Severity
        groups.create_role_groups(SCOPE)
        f = Finding("X", Severity.ERROR, "m", ("|world|sc_01|prp", "|world|gone"))
        vanished = selection.select_finding(f)
        self.assertEqual(vanished, ["|world|gone"])
        self.assertEqual(cmds.ls(selection=True, long=True), ["|world|sc_01|prp"])


class ContextNodeTests(unittest.TestCase):
    def setUp(self):
        new_scene()

    def test_roundtrip(self):
        self.assertIsNone(context_node.read())
        context_node.store("alpha", SCOPE, "sh010", "shot")
        self.assertEqual(context_node.read(),
                         {"project": "alpha", "scope": SCOPE, "container": "sh010", "target": "shot",
                          "schema": "1"})
        context_node.store("alpha", SCOPE, None, "sequence_layout")
        got = context_node.read()
        self.assertIsNone(got["container"])
        self.assertEqual(got["target"], "sequence_layout")
        self.assertTrue(context_node.clear())
        self.assertIsNone(context_node.read())
        self.assertFalse(context_node.clear())


if __name__ == "__main__":
    unittest.main()
