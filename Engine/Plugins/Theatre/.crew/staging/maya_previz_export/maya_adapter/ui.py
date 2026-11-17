"""Minimal cmds window: Check, Create role groups, Export (disabled)."""
from __future__ import annotations

import os

from maya import cmds

from ..core.checker import run_checks
from ..core.findings import Finding
from . import groups, selection
from .snapshot import build_snapshot

WINDOW = "theatrePrevizExportWin"


class PrevizExportWindow:
    def __init__(self) -> None:
        self._findings: list[Finding] = []
        self._list = ""
        self._status = ""

    def show(self) -> None:
        if cmds.window(WINDOW, exists=True):
            cmds.deleteUI(WINDOW)
        cmds.window(WINDOW, title="Theatre Previz Export", widthHeight=(520, 360))
        cmds.columnLayout(adjustableColumn=True, rowSpacing=4)
        cmds.button(label="Check", command=lambda *_: self.check())
        scope = os.environ.get("MVL_SCOPE") or ""
        cmds.button(
            label="Create role groups",
            enable=bool(scope),
            command=lambda *_: self.create_groups(scope),
            annotation=("" if scope else "needs MVL_SCOPE: the scope pick-list source is an open decision"),
        )
        cmds.button(
            label="Export",
            enable=False,
            annotation="package format awaiting lead ratification (doc 120)",
        )
        self._status = cmds.text(label="", align="left")
        self._list = cmds.textScrollList(
            numberOfRows=12, allowMultiSelection=False, height=240,
            selectCommand=lambda *_: self._on_select(),
        )
        cmds.showWindow(WINDOW)

    def check(self) -> None:
        report = run_checks(build_snapshot(), manny_reference=None)  # reference source: doc 120 open
        self._findings = list(report.findings)
        cmds.textScrollList(self._list, e=True, removeAll=True)
        for f in self._findings:
            cmds.textScrollList(self._list, e=True, append=f"[{f.severity.value.upper()}] {f.message}")
        cmds.text(self._status, e=True,
                  label=f"{len(report.errors)} error(s), {len(report.warnings)} warning(s)")

    def create_groups(self, scope: str) -> None:
        try:
            made = groups.create_role_groups(scope)
            cmds.text(self._status, e=True, label=f"created {len(made)} group(s)")
        except groups.GroupCreationError as exc:
            cmds.confirmDialog(title="Create role groups", message=str(exc), button="OK")

    def _on_select(self) -> None:
        idx = cmds.textScrollList(self._list, q=True, selectIndexedItem=True) or []
        if not idx:
            return
        vanished = selection.select_finding(self._findings[idx[0] - 1])
        if vanished:
            cmds.warning(f"{len(vanished)} node(s) no longer exist: {', '.join(vanished)}")


def show() -> PrevizExportWindow:
    w = PrevizExportWindow()
    w.show()
    return w
