# Camel

**Camel — The (un)official GUI wrapper for the Ollama-TUI framework**

Camel is a native, lightweight desktop GUI for the `ollama-tui` framework. It is a thin client: it never runs models, tools, or context logic itself. It talks to the local HTTP API of `ollama-tui --api` and renders the streamed reply.

Stack: **Qt6 Widgets and Qt Network only**. No Electron, no QWebEngine, no QML. Linux and FreeBSD first.

## What Camel does

Camel is a thin desktop client for the `ollama-tui --api` engine. It never runs models, tools, or context logic itself. It talks to the local HTTP API and renders the streamed reply.

## Features

- Native Qt6 desktop app with a VS Code-style layout: activity bar, side panel, chat, composer, and a resizable console.
- Streams replies over NDJSON and renders Markdown (headings, lists, code blocks with Copy, links, and more).
- Multiple backends: Ollama, OpenRouter, and OpenAI, with model lists and capability badges.
- Attach files and images; drag and drop onto the composer.
- a native, integrated text editor AND viewer called **Alpaca**
- Saved chats with auto-naming after the first reply.
- Context meter that updates while you type and while a reply streams.
- Console with timestamped, colour-coded output and command history.
- File-change approval panel for tool writes.
- Live system monitor (CPU, RAM, VRAM, swap) with sparklines.
- Settings for system prompt, temperature, top-p, top-k, and context tokens.
- Starts `ollama-tui --api` for you when it is not running.

## Trademark disclaimer

Ollama is a trademark of Ollama, Inc. Camel is an independent wrapper for the Ollama-TUI framework and is not affiliated with Ollama, Inc.

## Requirements

- Qt 6 (Widgets, Network)
- CMake 3.16 or newer
- A C++17 compiler
- `ollama-tui` built with the experimental `--api` mode, on your `PATH` (Camel starts it for you when needed)
- Optional: a local Ollama daemon on `http://127.0.0.1:11434` for local model lists and capabilities

## Install dependencies

### Linux (Debian/Ubuntu)

```sh
sudo apt install qt6-base-dev qt6-tools-dev cmake build-essential
```

### Linux (Fedora)

```sh
sudo dnf install qt6-qtbase-devel cmake gcc-c++
```

### FreeBSD

```sh
pkg install qt6-base cmake
```

`qt6-base` on FreeBSD includes Widgets and Network. On Linux the same modules ship in `qt6-base-dev`.

## Build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/camel
```

Or install:

```sh
cmake --install build
```

## Run

Start the engine yourself if you like:

```sh
ollama-tui --api            # listens on http://127.0.0.1:11435
./build/camel
```

If the engine is not running, Camel starts `ollama-tui --api` as a long-lived background process and waits for `GET /status` to answer.

## Layout (grayscale, sharp, VS Code-inspired)

- **Activity bar** (48 px, icon only): Chats, Models, Monitor, Context/Settings, Console, and About at the bottom. The active view gets a `#37373D` highlight with a light left accent bar.
- **Side panel** (236 px), changes with the selected activity:
  - **Chats** — `+ New Chat` and the session list. A new chat shows as `New chat (unsaved)` until the first AI reply finishes (`done`), then it is saved and auto-named from the first question.
  - **Models** — Backend dropdown (ollama / openrouter / openai), Model dropdown, Refresh models, capability badges (completion, tools, thinking, vision) and active-model info.
  - **Context & Settings** — session/context totals, system prompt, Temperature, Top P, Top K (horizontal sliders with numeric labels), Context tokens, Save settings, and feedback.
  - **Monitor** — compact live system monitor inside the side panel: CPU %, per-core bars, RAM, VRAM, and Swap/Page file, each with a small 60-second sparkline. Sampling runs at about 1 Hz only while this page is visible; the chat stays visible and usable beside it. Text elides and sparklines shrink to fit the 236 px panel, with vertical scrolling when needed.
- **Center** — minimal breadcrumb header (`backend / model` + live context meter + refresh), chat area with sharp 2 px bubbles, and the composer at the bottom. The context meter and the sidebar text stay in sync: it shows engine counts, adds a fast debounced `~` estimate for typed text and staged attachments, grows while a reply streams, and turns warning/critical colours near 80% / 95%. Unknown context limits show a clear message instead of `0 / 0`. Thinking / Tools pills sit above the input and only show when the active model supports them; Writes is always shown. Enter sends, Shift+Enter adds a line. Attach file adds a `[file: path]` note.
- **Console panel** (bottom, resizable, collapsible): a real ollama-tui style console with timestamped, coloured output, an input line with `Up`/`Down` history, Clear, and the file-change approval panel.
- **Theme** — neutral grayscale: `#181818` / `#1E1E1E` window, `#252526` rails, `#222222` / `#2A2A2A` cards, `#333333` / `#3C3C3C` borders, `#E8E8E8` text, `#8C8C8C` muted, `#37373D` selection. Status colours only where semantic: `#6A9955` / `#4EC9B0` green, `#F44747` red, `#DCDCAA` yellow. The Send button is light gray `#D4D4D4` with dark text. No purple accents.

## Markdown

AI replies are rendered as Markdown: headings, bold, italic, inline code, fenced code blocks (monospace card with language label and Copy button), ordered and unordered lists, blockquotes, links, and horizontal rules. Raw asterisks and backticks are not left in the text.

## Backends and model lists

- **ollama** — model list from the local daemon (`GET http://127.0.0.1:11434/api/tags`). Capabilities (thinking / tools / vision / completion) come from `POST /api/show`.
- **openrouter** — model list from `GET https://openrouter.ai/api/v1/models` (public). Tools, thinking (reasoning) and vision come from each model's `supported_parameters` and `architecture`.
- **openai** — model list from `GET <base>/models` using `OPENAI_API_KEY` (or the key and custom base URL saved in the ollama-tui config file, or `OPENAI_BASE_URL`). Without a key and custom server, a small built-in list of common chat models is shown.

Switching the backend posts `POST /config {"backend": ...}` immediately, refreshes the model dropdown for the new backend, and selects the first valid model of that backend if the old one does not belong to it (so OpenRouter/OpenAI never stay stuck on an Ollama model name). Changing the model posts `POST /config {"model": ...}`.

Keys and the custom base URL are read from `~/.config/ollama-tui/config.json` (`openrouter_key`, `openai_key`, `openai_base_url`), the same file the TUI writes, or from the `OPENROUTER_API_KEY` / `OPENAI_API_KEY` / `OPENAI_BASE_URL` environment variables.

## Console

Every command is sent to `POST /command` first. The current `ollama-tui --api` has no `/command` route (it answers 404), so Camel runs the command through the endpoints and daemon the API does expose, with the same command names and argument forms as the TUI console:

| Command | What Camel does |
|---|---|
| `:help`, `:h` | list commands |
| `:clear`, `:cls` | clear the console |
| `:status` | `GET /status` → backend, server, model, abilities, context, messages, generating |
| `:tokens`, `:usage` | context use and token totals seen by Camel |
| `:stop` | `POST /cancel` when a reply is running |
| `:switch`, `:model <name>` | `POST /config {"model": ...}` |
| `:backend <name>` | `POST /config {"backend": ...}` |
| `:models`, `:ls` | cached model list (fetches it when empty) |
| `:show`, `:info [model]` | Ollama `/api/show` capabilities, or cached cloud metadata |
| `:ps` | Ollama `GET /api/ps` loaded models |
| `:writes on\|off` | `POST /config {"writes": ...}` |
| `:thinking on\|off`, `:tools on\|off` | `POST /config` with capability check |
| `:system [text\|clear]` | update the system prompt and save via `POST /config` |
| `:set [temp\|top_p\|top_k\|ctx <value\|default>]` | show or change sampling settings via `POST /config` |
| `:cost`, `:price`, `:budget` | session token totals and prices/budget read from the ollama-tui config file |
| `:ctx`, `:context`, `:dump` | `GET /session` → chat messages |
| `:new` | `POST /new` |
| `:compact`, `:trash`, `:export`, `:chat` | explained as not available through `--api` |

Output is colour-coded: commands yellow, arguments gray, errors red, success green, stats teal, thinking and hints muted, prompts with the command highlighted. Every line is timestamped.

## API used

Base URL: `http://127.0.0.1:11435`

| Endpoint | Purpose |
|---|---|
| `GET /status` | backend, model, thinking/tools/writes, context estimate, generating flag (+ optional `supports_thinking`, `supports_tools`, `capabilities`, `models`, `available_models`, `settings` extensions) |
| `POST /chat` | `{"prompt":"..."}` — NDJSON stream of `thinking`, `token`, `pending_change`, `stats`, `error`, `done` events |
| `POST /cancel` | cancel the active generation |
| `POST /config` | set model, backend, thinking, tools, writes |
| `POST /new` | start a fresh chat |
| `GET /session` | current in-memory messages and pending changes |
| `POST /approve` | `{"accept":bool,"paths":[...]}` — resume after a `pending_change` |
| `POST /command` | tried first for console commands; 404 falls back to the API bridge |

## Current engine limits

The `ollama-tui --api` implementation in this tree:

- has no `/command` endpoint, so console commands run through the API bridge above;
- accepts only `model`, `backend`, `thinking`, `tools` and `writes` in `POST /config`, so system prompt, Temperature, Top P, Top K and Context tokens are posted but not persisted. Camel tells you with “Not saved: the engine did not confirm …” when that happens (the mock server confirms them, so the confirmation path is tested too);
- reports no capabilities in `/status`; Camel asks Ollama `/api/show` for local models and reads OpenRouter model metadata for cloud models. Unknown capabilities keep both toggles visible so you can still control the engine;
- has no endpoints for compacting, trash, export, cost or chat-dump beyond `/status` and `/session`.

## Project layout

```
CMakeLists.txt
main.cpp          — entry point, Fusion style, loads the QSS theme
mainwindow.h/.cpp — VS Code-style shell, activity bar, side panel views,
                    chat bubbles, composer, console bridge, sessions, approvals
apiclient.h/.cpp  — async QNetworkAccessManager wrapper, NDJSON parser,
                    Ollama and cloud model helpers
widgets.h/.cpp    — Markdown parser/renderer, ConsoleView with coloured lines,
                    drawn monochrome activity icons
style.qss         — grayscale sharp theme
resources.qrc     — embeds style.qss and icons/chevron-down.png
icons/            — small UI glyphs
mock-server.py    — test server with optional status extensions and /command 404
uitest.cpp        — headless UI test driver
camel_test.sh     — builds and runs the test suite against the mock server
```

## Tests

```sh
sh camel_test.sh
```

This builds the app and the headless test driver, runs 108 checks against `mock-server.py` (layout, dropdowns, capability gating, Markdown, code Copy, persistence rule, console commands, settings sync, approvals, cancel, error path, saved-session viewing) and the no-server start path.

Against a real engine:

```sh
XDG_DATA_HOME=/tmp/camel-real-home CAMEL_TEST_REAL=1 QT_QPA_PLATFORM=offscreen ./build-test/camel_uitest
```

## Notes

- Camel spawns at most one engine process and only when it started it; an engine you started yourself is left running.
- If the engine stops mid-session, a banner offers **Restart Engine** and **Terminal Fallback** (opens a terminal running `ollama-tui`). Saved chats live in `QStandardPaths::AppDataLocation/sessions.json`.
- The GUI never blocks: all network work uses Qt signals, NDJSON bytes are buffered and split on `\n`, and each `QNetworkReply` is released with `deleteLater()`.
- Enter sends only after `/chat` starts successfully; the input clears when the stream opens. While generating, Send becomes Stop and calls `/cancel`.

## License
GPLv3 — see `LICENSE` if present in your distribution.
