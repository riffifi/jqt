# JQt 0.1.0

Build desktop windows in Ject 1.0 using real Qt 6 Widgets. A small,
separate Python/PySide6 host owns the Qt event loop; your layouts,
event handlers and application state are Ject code. No Ject fork or
language changes are needed.

![Qt 6 gallery after a template selection and live Ject update](docs/gallery.png)

## Run the gallery

Requires Python with a supported PySide6 wheel and Ject 1.0 on PATH:

```sh
python3 -m venv .venv
.venv/bin/python -m pip install -r requirements.txt
.venv/bin/python qt_host.py -- ject examples/gallery.ject
```

The Qt host is shipped alongside the source. If consuming this
repository as a Ject dependency, keep a checkout of the same revision
to launch the host. From the application directory:

```sh
ject add jqt --git https://github.com/riffifi/jqt --branch main
ject install --locked
/path/to/jqt/.venv/bin/python /path/to/jqt/qt_host.py -- ject run
```

## Write an app

```ject
import "jqt" as qt

fn update(event)
    if event.id == "submit" and event.kind == "click"
        return [{id: "status", text: "Hello, " + event.values.name + "!"}]
    end
    return []
end

qt.run({title: "My app", width: 440, height: 220, body: qt.column([
    qt.input("name", "Ject"), qt.button("submit", "Greet"), qt.label("status", "Ready")
])}, update)
```

- Layouts: `row(children)`, `column(children)`, `splitter(children)` (horizontal). Wrap a child with `stretch(node, weight)` to allocate relative space; the default weight is zero.
- Controls: `label(id,text)`, `button(id,text)`, `input(id,text,placeholder="")`, `editor(id,text)` (plain text), `checkbox(id,text,checked=false)`, `listbox(id,items=[],selected=-1)`, `preview(id,markdown="")`. Widgets have unique nonempty IDs.
- Window: `run({title,width,height,body}, on_event=nil)`. Closes when the Qt window closes.
- Events: `ready` when the window appears; `click`, `change`, and listbox `select`. Each event carries `id`, `kind`, `text`, `checked`, `index`, and a `values` snapshot of editable controls keyed by ID. Lists use zero-based indices, with `-1` for no selection.
- Return `[]`/nil or an ordered list of patch dictionaries. Use `{id,text}`, `{id,checked}`, `{id,items,selected}`, `{id,markdown}` or `{id,enabled}` as applicable. Programmatic updates do not re-trigger events. A preview neither opens links nor loads document resources.
- Startup and each event reply have a 10-second timeout. Events run one at a time in the Ject subprocess while Qt stays responsive. Adjacent changes for the same widget may be coalesced if the backend is busy. The host sends arguments without a shell; stdin/stdout are reserved for JSON lines. Do not print from application callbacks. Closing a window shuts down the subprocess, forcefully if needed.

The screenshot was captured from Qt itself after a real automated selection,
checkbox click and button click, not mocked up. Run the interaction tests
on a headless Linux host:

```sh
QT_QPA_PLATFORM=offscreen .venv/bin/python smoke.py "$(command -v ject)"
QT_QPA_PLATFORM=offscreen .venv/bin/python gallery_test.py "$(command -v ject)" docs/gallery.png
```

This initial release is a small Widgets framework, not a binding for all
of Qt. Menus, dialogs, shortcuts, model/view data tables, custom drawing,
Qt Quick, bundling, and non-Linux verification are outside this release.
