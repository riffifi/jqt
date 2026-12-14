"""End-to-end validation and screenshot of the toolkit's widget gallery."""
import sys
from pathlib import Path

from PySide6 import QtCore, QtTest, QtWidgets
from qt_host import Host


def wait_until(predicate):
    for _ in range(250):
        if predicate():
            return
        QtTest.QTest.qWait(20)
    raise AssertionError("timed out waiting for gallery interaction")


base = Path(__file__).resolve().parent
app = QtWidgets.QApplication([])
window = Host([sys.argv[1], str(base / "examples/gallery.ject")])
left = QtCore.Qt.MouseButton.LeftButton
try:
    wait_until(lambda: window.built and not window.pending)
    assert window.failure is None
    w = window.widgets
    assert w["templates"].currentRow() == 0
    item = w["templates"].item(1)
    QtTest.QTest.mouseClick(w["templates"].viewport(), left,
                            pos=w["templates"].visualItemRect(item).center())
    wait_until(lambda: w["title"].text() == "Weekly review")
    assert w["note"].toPlainText() == "- Wins\n- Next steps"
    QtTest.QTest.mouseClick(w["priority"], left, pos=QtCore.QPoint(8, w["priority"].height() // 2))
    QtTest.QTest.mouseClick(w["apply"], left)
    wait_until(lambda: w["status"].text() == "Preview refreshed (priority)")
    assert "Weekly review" in w["preview"].toPlainText()
    assert "Next steps" in w["preview"].toPlainText()
    if len(sys.argv) == 3:
        assert window.grab().save(sys.argv[2])
finally:
    window.shutdown()
    window.close()
