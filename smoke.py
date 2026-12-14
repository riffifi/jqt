"""Offscreen real Qt end-to-end test; pass the Ject binary as argv[1]."""
import sys
from pathlib import Path

from PySide6 import QtCore, QtTest, QtWidgets
from qt_host import Host


def wait_until(predicate):
    for _ in range(250):
        if predicate():
            return
        QtTest.QTest.qWait(20)
    raise AssertionError("timed out waiting for Qt/Ject round-trip")


app = QtWidgets.QApplication([])
window = Host([sys.argv[1], str(Path(__file__).resolve().parent / "examples/demo.ject")])
try:
    wait_until(lambda: window.built and not window.pending)
    assert window.failure is None
    name = window.widgets["name"]
    assert name.text() == "Ject"
    name.setFocus()
    QtTest.QTest.keyClick(name, QtCore.Qt.Key.Key_A, QtCore.Qt.KeyboardModifier.ControlModifier)
    QtTest.QTest.keyClicks(name, "Leo")
    QtTest.QTest.mouseClick(window.widgets["greet"], QtCore.Qt.MouseButton.LeftButton)
    wait_until(lambda: window.widgets["result"].text() == "Hello, Leo!")
    assert window.isVisible()
    if len(sys.argv) == 3:
        assert window.grab().save(sys.argv[2])
finally:
    window.shutdown()
    window.close()
