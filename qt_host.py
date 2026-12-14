"""Qt Widgets host for the JQt JSON-lines transport."""
import json
import sys
from collections import deque

from PySide6 import QtCore as C, QtGui as G, QtWidgets as W

MAX_FRAME = 4_000_000
TEXT = W.QLabel, W.QPushButton, W.QCheckBox, W.QLineEdit
class Preview(W.QTextBrowser):
    def loadResource(self, _kind, _url):
        return None


WIDGETS = dict(label=W.QLabel, button=W.QPushButton, checkbox=W.QCheckBox,
               input=W.QLineEdit, editor=W.QPlainTextEdit, listbox=W.QListWidget,
               preview=Preview)


class Host(W.QMainWindow):
    def __init__(self, command):
        super().__init__()
        self.widgets = {}
        self.queue = deque()
        self.pending = False
        self.built = False
        self.closing = False
        self.buffer = bytearray()
        self.failure = None
        self.proc = C.QProcess(self)
        self.proc.setProcessChannelMode(C.QProcess.ProcessChannelMode.ForwardedErrorChannel)
        self.proc.readyReadStandardOutput.connect(self.receive)
        self.proc.started.connect(lambda: self.proc.write(b"jqt-1\n"))
        self.proc.errorOccurred.connect(lambda _: self.fail(self.proc.errorString()) if not self.closing else None)
        self.proc.finished.connect(self.process_finished)
        self.timer = C.QTimer(self)
        self.timer.setSingleShot(True)
        self.timer.timeout.connect(lambda: self.fail("Ject backend did not reply within 10 seconds"))
        self.timer.start(10_000)
        self.proc.start(command[0], command[1:])

    def process_finished(self, code, _status):
        self.receive()
        if not self.closing:
            self.fail(f"Ject backend exited unexpectedly ({code})")

    def fail(self, error):
        if self.failure is None:
            self.failure = str(error)
            print(f"jqt: {error}", file=sys.stderr)
            W.QApplication.exit(1)

    def receive(self):
        self.buffer.extend(self.proc.readAllStandardOutput().data())
        try:
            while (i := self.buffer.find(b"\n")) >= 0:
                if i > MAX_FRAME:
                    raise ValueError("protocol message too large")
                line = bytes(self.buffer[:i])
                del self.buffer[:i+1]
                self.message(json.loads(line))
            if len(self.buffer) > MAX_FRAME:
                raise ValueError("protocol message too large")
        except (ValueError, KeyError, TypeError, AttributeError, RecursionError) as exc:
            self.fail(exc)

    def message(self, msg):
        self.timer.stop()
        if not self.built and msg["type"] == "ui":
            spec = msg["spec"]
            width, height = spec.get("width", 800), spec.get("height", 600)
            if type(width) is not int or type(height) is not int or not (1 <= width <= 10000 and 1 <= height <= 10000):
                raise ValueError("invalid window dimensions")
            self.setWindowTitle(spec.get("title", "JQt"))
            self.resize(width, height)
            self.setCentralWidget(self.build(spec["body"]))
            self.built = True
            self.show()
            self.send_event("", "ready")
        elif self.built and self.pending and msg["type"] == "patch":
            if not isinstance(msg["patches"], list):
                raise ValueError("patches must be an array")
            for patch in msg["patches"]:
                self.update_widget(self.widgets[patch["id"]], patch)
            self.pending = False
            self.dispatch()
        else:
            raise ValueError("unexpected backend message")

    def build(self, node):
        kind = node["type"]
        if kind in ("row", "column", "splitter"):
            box = W.QSplitter() if kind == "splitter" else W.QWidget()
            if kind == "splitter":
                for child in node["children"]:
                    box.addWidget(self.build(child))
                    box.setStretchFactor(box.count() - 1, self.stretch(child))
                return box
            layout = (W.QHBoxLayout if kind == "row" else W.QVBoxLayout)(box)
            for child in node["children"]:
                layout.addWidget(self.build(child), self.stretch(child))
            return box
        widget = WIDGETS[kind]()
        name = node["id"]
        if not isinstance(name, str) or not name or name in self.widgets:
            raise ValueError(f"invalid or duplicate widget id {name!r}")
        self.widgets[name] = widget
        widget.setObjectName(name)
        if isinstance(widget, W.QLabel):
            widget.setTextFormat(C.Qt.TextFormat.PlainText)
        if isinstance(widget, W.QTextBrowser):
            widget.setOpenLinks(False)
            widget.setOpenExternalLinks(False)
        self.update_widget(widget, node)
        for cls, signal, event_kind in [
            (W.QPushButton, "clicked", "click"), (W.QLineEdit, "textEdited", "change"),
            (W.QPlainTextEdit, "textChanged", "change"), (W.QCheckBox, "toggled", "change"),
            (W.QListWidget, "currentRowChanged", "select"),
        ]:
            if isinstance(widget, cls):
                getattr(widget, signal).connect(lambda *_args, n=name, e=event_kind: self.send_event(n, e))
                break
        return widget

    @staticmethod
    def stretch(node):
        value = node.get("stretch", 0)
        if type(value) is not int or not 0 <= value <= 1000:
            raise ValueError("stretch must be an integer from 0 to 1000")
        return value

    @staticmethod
    def update_widget(widget, data):
        with C.QSignalBlocker(widget):
            if "text" in data:
                if isinstance(widget, TEXT):
                    widget.setText(data["text"])
                elif isinstance(widget, W.QPlainTextEdit):
                    widget.setPlainText(data["text"])
            if isinstance(widget, W.QLineEdit) and "placeholder" in data:
                widget.setPlaceholderText(data["placeholder"])
            if "enabled" in data:
                widget.setEnabled(data["enabled"])
            if isinstance(widget, W.QCheckBox) and "checked" in data:
                widget.setChecked(data["checked"])
            if isinstance(widget, W.QListWidget):
                if "items" in data:
                    widget.clear()
                    widget.addItems(data["items"])
                if "selected" in data:
                    widget.setCurrentRow(data["selected"])
            if isinstance(widget, W.QTextBrowser) and "markdown" in data:
                widget.document().setMarkdown(data["markdown"], G.QTextDocument.MarkdownFeature.MarkdownNoHTML)

    def values(self):
        result = {}
        for name, widget in self.widgets.items():
            if isinstance(widget, W.QLineEdit):
                result[name] = widget.text()
            elif isinstance(widget, W.QPlainTextEdit):
                result[name] = widget.toPlainText()
            elif isinstance(widget, W.QCheckBox):
                result[name] = widget.isChecked()
            elif isinstance(widget, W.QListWidget):
                result[name] = widget.currentRow()
        return result

    def send_event(self, name, kind):
        if self.closing:
            return
        values = self.values()
        val = values.get(name)
        event = dict(id=name, kind=kind, values=values,
                     text=val if isinstance(val, str) else "",
                     index=val if type(val) is int else -1,
                     checked=val if isinstance(val, bool) else False)
        if self.queue and kind == "change" and self.queue[-1]["kind"] == kind and self.queue[-1]["id"] == name:
            self.queue[-1] = event
        else:
            self.queue.append(event)
        if len(self.queue) > 128:
            self.fail("application is too slow to process events")
            return
        self.dispatch()

    def dispatch(self):
        if self.pending or not self.queue or self.closing:
            return
        packet = json.dumps(self.queue.popleft(), separators=(",", ":")).encode()
        if len(packet) > MAX_FRAME:
            self.fail("event exceeds transport size limit")
            return
        self.pending = True
        self.timer.start(10_000)
        self.proc.write(packet + b"\n")

    def shutdown(self):
        self.closing = True
        if self.proc.state() != C.QProcess.ProcessState.NotRunning:
            self.proc.write(b'{"kind":"close"}\n')
            self.proc.closeWriteChannel()
            if not self.proc.waitForFinished(750):
                self.proc.terminate()
            if not self.proc.waitForFinished(750):
                self.proc.kill()
                self.proc.waitForFinished(1000)


def main(args):
    if len(args) < 2 or args[0] != "--":
        print("usage: python3 qt_host.py -- ject run [package or script]", file=sys.stderr)
        return 2
    app = W.QApplication([sys.argv[0]])
    window = Host(args[1:])
    app.aboutToQuit.connect(window.shutdown)
    return app.exec()


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
