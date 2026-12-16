# Notes: a complete small application

`funkgui_example_app` is a note-taking program of the kind people write with Electron, written with FunkGui instead:
one native window drawn by the GPU, no browser, no markup. It is meant to be used, and to be copied: the way it is
split into files is the way we suggest you split yours.

![Notes](../pictures/app.png)

| Light theme | Asking before a delete | 10,000 notes | Below 720 px |
| --- | --- | --- | --- |
| ![light](../pictures/app-light.png) | ![dialog](../pictures/app-dialog.png) | ![10k](../pictures/app-10k.png) | ![narrow](../pictures/app-narrow.png) |

(Drawn by FunkGui's CPU rasteriser in `fg.examples`; the GPU draws the same, as `fg.examples.run.app` shows.
`FUNKGUI_NOTES_DEMO=10k` or `=dialog` starts the program in those states, for pictures.)

What it does: a toolbar (new, delete, search, theme, a "..." menu); a sidebar of tags that slides away; a list of notes
that stays fast at 10,000 (the menu can generate them); an editor with a title, tags (removable badges and a popover
to add one), an attached picture and the body (prose in Inter: `ui::textArea`, which wraps, takes any UTF-8 text and an
input method's composition); a status bar with the counts and the saved state. Keys: Ctrl+N (Cmd+N
on a Mac) makes a note, Ctrl+F searches, the arrows move through the list, Delete deletes (it asks), Escape backs out,
Ctrl+S saves, Ctrl+O opens, Ctrl+E exports. A right click on a row opens its menu; a double click opens the note in a
window of its own. Drop a `.txt` or `.md` file on the window to import it, or a picture to attach it. Closing with
unsaved changes asks first. The session is kept between runs (autosave every 5 seconds), in `notes-autosave.txt`
beside FunkGui's preferences, in the folder `App::preferencesPath()` names (`~/Library/Application Support/<folder>/`
on macOS, `%APPDATA%\<folder>\` on Windows, `~/.local/share/<folder>/` on Linux; `FUNKGUI_PREFS_DIR` when set). A
note's own window is named after the note and follows its title as it is typed in either window.

## The files

| File | What it is |
| --- | --- |
| `Model.h` | The data: notes, a change counter, the dirty flag, observers, the text file format. Plain C++, no FunkGui. |
| `Theme.h` | The look: a style sheet of class rules, a dark and a light token set, the face (Inter), the icons. |
| `NotesView.h` | The two Views and `Shell`, the interface to the world outside the window. |
| `NotesView.cpp` | What the main window shows: `build()` and one small function per part (toolbar, sidebar, row, editor...). |
| `NotesCommands.cpp` | What the main window does: the commands, keys, files, drops, menus, the export's progress. |
| `NoteWindow.cpp` | The one-note window: a second View over the same model. |
| `main.cpp` | The desktop: `funkgui::desktop::App`, the windows, the export's worker thread, autosave. |

## The architecture: model, build, events, model

**State lives in two places.** The notes live in the `Model`, which every window shares and which knows nothing about
windows. What only one window cares about (which note is selected, the search text, which dialog is open, whether the
sidebar is shown) lives in that View's members. Anything the library keeps for you lives in the View by element id:
hover, focus, scroll offsets, a text field's caret and undo history. The body is one `textArea` element whose
`documentKey` is the note's id, so it keeps a caret, a scroll position and an undo history per note: switching notes
and back finds each as it was left, and Ctrl+Z never brings one note's text into another. No widget holds a copy of
a note.

**`build()` describes the window for the current state**, from scratch, every time something changed. It is plain C++:
`if` for what is shown (`if (narrow) ... else ...`), loops for lists, small functions that return `Element`s
(`toolbar(cx)`, `noteRow(cx, note)`, `editor(cx, narrow)`). It never changes state. FunkGui keeps the retained
state by id across builds and lays out, restyles and repaints only what it must; an idle window builds and draws
nothing (the test checks: 300 idle frames, 0 built, 0 drawn).

**Events change state, and the View rebuilds.** Handlers (`onClick`, `onKeyDown`, a text field's `onChange`) call a
command (`newNote()`, `select(id)`) or edit the model (`model_.edit(id, [&](Note& n) { n.title = s; })`). Any handler
that ran makes the View rebuild once the event is over, so a handler never calls `invalidate()`. A command called
from anywhere else (a menu's callback, `main()`, a test) calls `invalidate()` itself.

**Values flow down, changes flow up.** The components are controlled: `textInput(cx, id, note.title, onChange)`
shows the model's title and reports edits; it does not keep the title. The same holds for every component.

## How windows share a model

The main window and each one-note window are separate Views. Each registers an observer with the model in its
constructor, `observer_ = model_.observe([this] { invalidate(); })`, and removes it in its destructor. When either
edits a note, the model notifies both; each rebuilds at its next tick and shows the new text (a text field adopts a
value that changed elsewhere; the body takes it as a new document, with no undo step). That is the whole mechanism: no messages between windows, no shared widgets.

Two rules make it safe. Every change to the model happens on the UI thread (the worker below never touches it), so the
observers run there too. And the model outlives every View: `main()` declares it before the App, so the windows the
App owns are destroyed first.

## How a worker thread reports back

"Export as Markdown" runs on a `std::thread` (`DesktopShell::exportMarkdown` in `main.cpp`). It is given a copy of the
notes, so it shares nothing with the UI while it works. It reports with `App::post([...] { view->exportProgress(p); })`:
`post()` may be called from any thread and runs the function on the UI thread at the next turn of the loop, where the
View may be touched. The View shows the progress in a toast, and when the export is done the toast goes away by
itself after `App::after(seconds, ...)`, a timer on the same loop. The thread is joined before the App goes.

## The Shell: what keeps the Views testable

A View never sees `funkgui::desktop::App`. What it needs from outside (set the window's title, open another window, run
an export, start a timer, quit) is the small `Shell` interface in `NotesView.h`; `main.cpp` implements it over the App,
and FunkGui's test (`test/unit/examples.cpp`, `fg.examples`) implements it with a stub and drives a whole session
through `HeadlessHost`: it types a title and a body, tags the note, searches, moves with the arrows, deletes through the
dialog, saves and opens through the scripted file dialogs, drops a file and a picture, edits in a second View and
checks the first one follows, resizes to the narrow layout, and generates 10,000 notes. Menus, file dialogs and the
clipboard are not in the Shell: they are `HostServices`, which every host (`HeadlessHost` included) serves.

## Looks

`Theme.h` builds one `StyleSheet` per View from class rules (`.row:selected`, `.side-item:hover`,
`textinput.note-title`), each a function of the tokens, and two token sets. Switching theme is one `setTokens()`:
the toolbar's sun/moon button sets the machine-wide theme preference (`UiPreferences::setTheme`), every window follows
it, and each View's `update()` swaps its tokens. Inter (`fonts/Inter/`, copied beside the executable) is the face; when
the file is missing the bundled face is used. Icons are tiny SVGs that stroke with `currentColor`, one `SvgPicture`
per place and colour (see below).

## What the library lacks (found while writing this)

- A `focus(id)` asked from a handler for an element that the coming rebuild creates is dropped unless something else
  already asked for the rebuild; `NotesView::tagsRow` calls `invalidate()` first.
- An `SvgPicture` shown in two colours shows the last one, hence one picture per place and colour in `Icons`.
