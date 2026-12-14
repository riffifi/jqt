# JQt 0.9.0

Build desktop windows in Ject 1.0 using real Qt 6 Widgets. A small,
C++ Qt runtime owns the event loop inside the Ject process; your layouts,
event handlers and application state are Ject code. No Ject fork or
language changes are needed.

![Qt 6 gallery through the native Ject ABI](docs/gallery.png)

## Install

Requires the Ject 1.0 CLI, Qt 6 development headers and libraries,
a C++17 compiler, Cargo, and pkg-config. Tested on Linux with Qt 6.8.
On Debian/Ubuntu install `qt6-base-dev g++ pkg-config`; install the Rust
toolchain if you do not already have Cargo.

From your Ject app directory:

```sh
ject add jqt --git https://github.com/riffifi/jqt --branch main
ject native trust jqt
ject install --locked
ject run
```

Ject builds the Qt integration during installation or when needed at run
time. The one-time `ject native trust jqt` approves compiling and loading
the native dependency in that project. The app needs no GUI subprocess,
Python, or separate launcher.

From the JQt source checkout, run the gallery:

```sh
cd examples
ject native trust jqt
ject install
ject run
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
- Window: `run({title,width,height,body}, on_event=nil,stylesheet="")`. Closes when the Qt window closes.
- Events: `ready` when the window appears; `click`, `change`, and listbox `select`. Each event carries `id`, `kind`, `text`, `checked`, `index`, and a `values` snapshot of editable controls keyed by ID. Lists use zero-based indices, with `-1` for no selection.
- Return `[]`/nil or an ordered list of patch dictionaries. Use `{id,text}`, `{id,checked}`, `{id,items,selected}`, `{id,markdown}` or `{id,enabled}` as applicable. Programmatic updates do not re-trigger events. A preview neither opens links nor loads document resources.
- Callbacks run on the Qt main thread. Keep them fast and do not call
  `qt.run` inside a running window. The optional third argument sets a Qt
  stylesheet (raw QSS text).
- Use `{action:"close"}` to end the window, or
  `{action:"capture",path:"window.png"}` to save a local PNG screenshot.
  A callback failure is returned to Ject rather than ignored.

The screenshot above was captured from the running Qt gallery through
the native Ject ABI:

```sh
(cd examples && QT_QPA_PLATFORM=offscreen JQT_GALLERY_CAPTURE=../docs/gallery.png ject run)
```

To run the separate native QtTest click-and-change fixture:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

The vendored `native/ject-native` SDK is from the [Ject v1.0.0 JGUI
package](https://github.com/riffifi/ject/tree/v1.0.0/packages/jgui/native/ject-native)
and distributed under [the upstream MIT license](native/ject-native/LICENSE.md).

JQt 0.9.0 is a small Widgets framework, not a binding for all of Qt.
Custom drawing, Qt Quick, bundling, and non-Linux
verification are outside this release.

### Protect an unsaved window

Set `confirm_close: true` in the window spec to opt in. A native window
close then emits `kind: "close-request"` with the current editable values
and is canceled unless your handler returns `{action:"close"}`. Explicit
close patches, including those returned by a later confirmation handler,
bypass the guard. Without opt-in, closing works as before.

A handler can ask what to do with an asynchronously shown native dialog:

```ject
if event.kind == "close-request"
    return [{action:"confirm", id:"save-check", title:"Unsaved note",
             text:"Save your changes before leaving?",
             buttons:["save","discard","cancel"], default:"cancel"}]
end
if event.kind == "confirm" and event.id == "save-check" and event.text == "discard"
    return [{action:"close"}]
end
```

Include the Cancel button; the other two buttons are optional. A response
event has kind `confirm`, the dialog ID, and the chosen button name in
`text`. Escape and window dismissal count as Cancel. Dialog text is plain
text. Handle Save in the app and request close only after saving succeeds.

### Menus and keyboard shortcuts

Opt in by adding `menus` to the window spec. Each item sends an
`action` event with its ID and current editable window values:

```ject
let menus = [
    {title:"&File", items:[
        {id:"menu-save", text:"&Save", shortcut:"Ctrl+S"},
        {separator:true},
        {id:"menu-close", text:"&Close", shortcut:"Ctrl+Q"}
    ]}
]
```

Set `enabled:false` initially, or update an action with
`{action_id:"menu-save", enabled:false}`. A widget patch such as
`{id:"search", focus:true}` moves keyboard focus to that widget.
Menus use real Qt actions scoped to the current window. Action IDs
must be unique among menu items. Shortcuts use single chords in Qt
portable notation and must use Ctrl, Alt, or Meta; duplicate shortcuts
and common editing or system chords are rejected. The menu bar does not
replace your close guard: use the same save/discard logic when handling
a Close menu action.

### Open and save file pickers

Open a native Qt file picker asynchronously from a handler:

```ject
if event.kind == "action" and event.id == "export"
    return [{action:"file-dialog", id:"export-file", mode:"save",
             title:"Export Markdown", filter:"Markdown (*.md)",
             path:"note.md", suffix:"md"}]
end
if event.kind == "file-dialog" and event.id == "export-file" and event.accepted
    # event.text is the chosen absolute filename. The app decides what to write.
end
```

Use `mode:"open"` to choose one existing local file, or `mode:"save"` to
choose a destination. The initial `path` may be a directory or a suggested
filename; it does not grant filesystem access. `filter` is an optional Qt
name filter. On save, the optional `suffix` adds a default extension when
none was entered (write `md`, not `.md`). The result carries `accepted`,
`text`, and the usual `values` snapshot. Cancellation sets `accepted:false`
and an empty `text`. Only one modal can be open at a time. JQt does not
read, create, or overwrite the chosen file. The calling app must handle I/O,
race conditions, and its own overwrite policy.

### Window status bar

A window can opt into a native Qt status bar with a stretchable message
on the left and fixed-width indicators on the right:

```ject
let message = qt.label("status", "Ready")
message.accessible_name = "Action status"
let status_bar = {message: message, stats: [qt.label("count", "0 words")]}
# Add status_bar: status_bar to the qt.run window spec.
# Return [{id:"status",text:"Saved"},{id:"count",text:"42 words"}] to update.
```

The optional `message` and every entry of `stats` must be `qt.label`
widgets with IDs unique in the window, including other widget IDs. Labels
use plain text, expose their text to accessibility tools, and can declare
an explicit `accessible_name`. The bar defaults to the accessible name
`Window status`; use `status_bar.accessible_name` to customize it.

### Editor navigation and outline activation

Return `{id:"editor",line:42,focus:true}` to jump to the beginning of line
42 in a plain-text editor. Lines are one-based logical document lines, not
wrapped visual lines. The cursor is revealed without editing the text or
emitting a change callback. The optional `focus:true` moves keyboard focus
to the editor. Invalid lines (including zero, fractional values, and
positions beyond the document) are rejected. An empty document has line 1.
When a patch replaces both the text and the line, the line is validated
against the new text.

Set `activate:true` on a listbox specification to receive an
`activate` event (with its selected `index`) when Qt activates the
current item, including with Return. Selection changes still emit
`select`. Set `visible:false` when creating a leaf widget, or send
`{id:"outline",visible:true}` to reveal it later. Showing or hiding a
widget does not change its contents.

### Lock a workspace before reading it

`qt.lock_workspace(path)` returns the canonical absolute path and holds a
nonblocking lock until the process exits (including after a window closes).
Call it **before reading** and use its returned path for all reads and writes:

```ject
let path = qt.lock_workspace("notebook.json")
```

A second cooperating process fails immediately rather than opening stale
contents; repeated calls in the owner process are idempotent. The parent
directory must exist and be writable. JQt resolves symlinks to existing
targets and symlinked parents for new files, rejects dangling symlinks and
Linux hard-linked files, and reserves names ending in `.jqt-lock` or `.jqt-lock.rmlock` for lock
sidecars. Use UTF-8 paths in trusted local Linux directories; this is not a
lock against programs that bypass the API, aliases such as separate bind
mounts, or directories modified concurrently by untrusted users.

Run the Linux multi-process regression with `bash examples/test-lock.sh`
(optionally set `JECT` to the absolute path to the Ject 1.0 CLI).
