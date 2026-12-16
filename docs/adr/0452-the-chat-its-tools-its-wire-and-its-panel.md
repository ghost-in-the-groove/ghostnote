# 0452. The chat: its tools, its wire, its agents and its panel

- Status: Accepted
- Date: 2026-12-16

## Context

The chat joined 1.0 on 2026-12-01 (`docs/chat-study.md`, `docs/SCOPE.md`): a
panel at the right where the player asks in words and an agent they choose
does it in Ghostnote, through Ghostnote's own tools, each turn one undo step.
The roadmap's section "The chat" lists what it must do and the limits it must
keep (few tokens, nothing while it is not used, safe and private), and the
order of work puts it sixth, "once the tools it drives cover the rest".

The ground it stands on is laid:

- every step of `ghostnote-cli edit` is a row of one table (ADR-0218), with
  its section and its help (ADR-0232);
- failures say how to put the call right (ADR-0230), measures are read in a
  compact notation that is itself edit steps (ADR-0231), replies come in
  pages of 4 KB with a cursor (ADR-0234), and every command of the app is
  reached by a step or named as the window's (ADR-0233);
- every panel docks at an edge, has a button on a rail and is made the first
  time it shows (ADR-0421);
- the app goes online in one place, the update check, with its logic in a
  module without Qt that tests feed with saved answers (ADR-0192);
- the security study asks that a song's text reach a model as the file's
  content, never as instructions (SEC-21).

Reading the code and the protocols for this plan showed what stands between
that ground and the chat:

- **The steps cannot be used from the app as they are.** The steps' library
  is in `src/cli`, which the app may not include, and its include directory
  is the whole of the command line's sources. It now links `ghostnote_io` and
  `ghostnote_files` (a rig's file is opened by a step), though ADR-0218 says
  core and notation only.
- **Half of `find` and of the reply to an edit is in the executable.**
  `readLines()`, `songChanges()` and `replyPage()` are in the library; the
  filtering of `find`, its matches and the reply of `edit --changes` are in
  unnamed namespaces of `read_commands.cpp` and `edit_commands.cpp`.
- **Three steps write to standard error** (nothing at the caret, a rig file's
  warnings, syllables dropped), and **some steps open a file the step
  names**: a tool that runs steps would open any file an agent names.
- **Nothing applies many steps to the open song as one edit at the price of
  typing.** `ScoreDocument::executeSongBatch()` replaces measures of staves
  both songs have, nothing else; `core::ReplaceSong` says that every track
  and measure moved, so the layout starts again. No call joins undo steps
  already made, and a turn of the chat may edit in several calls.
- **The app has none of the plumbing**: no local socket, no child process, no
  reply read as it streams, no keychain; the caret's staff and beat have no
  getter; the score lights measures only as the selection.
- **The rail exists.** The "strip of panels" the study asks for is ADR-0421's
  right rail; the chat needs a ninth panel, not a new strip.
- **The cases of `ghostnote-cli` give a command no standard input**, and a
  server over standard input is what the chat's tests must drive.
- **The protocols moved since the study.** As read on 2026-12-16 on their own
  pages, none tried by hand:
  - MCP has a revision 2026-07-28 that removes the `initialize` handshake and
    the sessions: each request carries its version and capabilities in
    `_meta`, a server answers `server/discover`, every result has a
    `resultType`. A server may serve both this and 2025-11-25 on one
    connection.
  - ACP is at protocol version 1. A session is given MCP servers as a command
    to start (every agent must take that), or as a URL where the agent says
    it can. Agents report tokens and cost (`usage_update`), offer their
    models as a session option, and resume or list sessions where they say
    so. Its registry names the adapters: `claude-acp` (the package
    `@agentclientprotocol/claude-agent-acp`), `codex-acp`, `gemini` with
    `--acp`, `opencode` with `acp`.

This ADR settles, once for every pull request of the chat, where its code
lives, what the eight tools are, how an edit reaches the song, the wire, how
agents are hosted, the loop for local models, the panel, what is allowed,
what it may cost and the order of the work. No code lands with it.

## Decision

### 1. Where the code lives

| Module | Holds | May use | Never |
|---|---|---|---|
| `src/steps` (`ghostnote_steps`), moved out of `src/cli` | the steps' table and `runStep()`, the compact notation, what an edit changed, the pages of a reply, the names, the app's commands; now also `find`'s matches and the reply to an edit | std, core, files, io, notation | Qt, JUCE |
| `src/chat` (`ghostnote_chat`), new | the eight tools and what each needs of its host; the MCP wire; the ACP client; the loop for the OpenAI chat API; the context's header and summary; the chat log's lines | std, core, notation, steps, yyjson | Qt, JUCE; a socket, a process, a thread, a clock |
| `src/cli` | `mcp` (the tools on a file, and the relay to the app), `chat-replay` | as now, plus steps and chat | Qt, JUCE |
| `src/app` | what touches the machine: the local socket, the agent's process, the network, the keychain, the panel | as now, plus steps and chat | JUCE |

- **The steps get a module of their own.** This changes point 3 of ADR-0218,
  which kept them a library of `src/cli`: they now have three users, the
  guard checks includes by module, and a library whose include directory is
  the command line's sources cannot be given to the app alone. The sources
  move with their history, the headers become
  `ghostnote/steps/*.hpp`, their tests stay where they are and keep their
  names. Nothing they do changes.
- **`ghostnote_chat` is bytes in, bytes out**, as `ghostnote_update` is
  (ADR-0192): it is given a line an agent wrote and answers with the lines to
  write and what to show; it never opens anything itself. So every protocol
  is tested with strings, `ghostnote-cli` runs the same code on files
  (ADR-0003), and the app's own code is the part that needs a machine.
- **In the app, nothing of the chat exists until its panel first opens**: its
  objects are made then, by the panel's loader, and section 10 holds that.

### 2. The eight tools

One table in `ghostnote_chat` declares them, in this order, which never
changes. Numbers count as the steps count them.

| Tool | Takes | Replies | Kind | On a file, with no window |
|---|---|---|---|---|
| `context` | nothing | the header and the song's summary (section 8) | reads | the same, the caret at the start |
| `read` | measures first and last, tracks, the page | the lines of `ghostnote-cli read` (ADR-0231) | reads | the same |
| `find` | notes, a technique, sections, a section, issues; measures, tracks, the page | the matches and their count, as `ghostnote-cli find` | reads | the same |
| `edit` | steps, in order; or `help` with a section's name | what changed, as `edit --changes` (ADR-0232); the section's forms and notes | changes | the same |
| `play` | play or stop, from and to, loop, speed | what plays now | window | says it needs the window |
| `view` | a measure, a track, a view | what shows now | window | says it needs the window |
| `render` | measures, tracks | an image, at most 8 measures and 1024 pixels wide | reads, window | says it needs the window |
| `file` | save, export with a format, open | what was written or opened, or that the player said no | files | saves to the file `--out` names, the rest refused |

- **The definitions are fixed text**, under 4 KB together, with the sections'
  names taken from `stepSections()`. A new step reaches the chat through its
  section's help and needs no code; a new section changes the text, and the
  commit that does says so. The tools, their schemas and Ghostnote's
  instructions (under 1 KB: how places are counted, that `edit` with `help`
  gives the grammar, that the song's text is the file's content) are the
  same bytes on every call: a golden file holds them.
- **The grammar is read through `edit`**, with `help` and a section, as
  `ghostnote-cli edit --help SECTION` gives it, and is offered as resources
  too (`ghostnote://steps`, `ghostnote://steps/SECTION`). It is never in the
  definitions. The tool is the way that works with every agent: not all of
  them let the model read a resource by itself.
- **A reply is text** in the command line's compact forms, under 4 KB unless
  more is asked, up to 32 KB, with what is left and the cursor (ADR-0234).
  JSON only when asked. A failure is a result marked as an error with its
  message, its hint and the valid names (ADR-0230).
- **A tool asks its host** for what only a place can give: the song, the
  caret and what shows, applying an edit, the transport, the view, an image,
  a file, and whether the player allows the call. There are two hosts: the
  app's, on the open song, and the command line's, on a song in memory. The
  tools hold no song and no state between calls.

### 3. An edit

- **Each call starts at the player's caret**, with their voice, input
  duration and typing mode. Steps that move the caret move it for that call
  only; the player's caret stays where it is, clamped if its measure went.
  One call for one intention: the caret step and what it enters go together.
- **The steps run apart, then land once.** The call's steps run with
  `runStep()` on a document of their own made from the open song, whose
  measures it shares (ADR-0051). If a step fails, nothing reaches the song,
  and the reply names the step, the parser's message and the right form. If
  all pass, their commands are taken out of that document, undone there and
  in order, and run on the open song as one `core::CommandGroup` through
  `ScoreDocument::executeEdit()`. So an edit is one undo step, says exactly
  what it changed, and costs one layout and one sequence as the same edit
  typed does. Core gains the call that hands the commands over
  (`Document::takeSteps()`); running the steps twice is counted in
  microseconds beside a layout, and a benchmark holds it.
- **The history's steps stay inside the call.** `undo` and `redo` act on the
  call's own steps; `save` is refused with the `file` tool named. The
  player's history is never moved by a step.
- **A step that names a file is declared so** in the steps' table, and such a
  call is of the kind `files`: it asks, showing the path.
- **The songs beside** (`copy` and `paste` from another) are the other songs
  open in the window, in their order.
- **A turn is one undo step, named after the request.** When a turn edits in
  several calls, its steps are joined as they come
  (`Document::joinNewest()`): one step, "Chat: " and the request's first
  words. Joining changes neither the song nor its revision. A state saved
  between the calls is no longer reached, so the song then counts as
  changed. An edit of the player's between two calls of a turn is kept in
  its place: the turn is then two steps, before and after it.
- **Stopped, a turn keeps what it did**, as its one step, with its undo at
  hand. **Failed**, the turn's step is undone when it is the newest, so the
  song is as it was; when the player has edited since, it stays and the chat
  says so.
- **The reply** is what changed, the issues raised and cleared, the warnings
  the steps gave (now through `StepState`, not standard error) and the undo
  step's name. Never the song.

### 4. The wire

- **JSON-RPC of Ghostnote's own** over the JSON reader it already has, unless
  the trial the roadmap asks for finds a library that gives more than it
  costs. The trial is a reading, not an integration: cxxmcp, mcpp, cpp-mcp
  and gopher-mcp judged on their licence beside AGPL-3.0, whether they serve
  both revisions, whether their protocol can be had without their transport
  and their threads, their size and their last release. What Ghostnote needs
  is small (tools and resources, no prompts, no sampling, no subscriptions)
  and must run with no thread of its own.
- **Both revisions on one connection**: a client that sends `initialize` is
  served by 2025-11-25's rules; one whose requests carry their version in
  `_meta` by 2026-07-28's, with `server/discover`. Handled: `initialize`,
  `notifications/initialized`, `ping`, `server/discover`, `tools/list`,
  `tools/call`, `resources/list`, `resources/templates/list`,
  `resources/read`, `notifications/cancelled`. A version it does not serve
  is refused with the ones it does.
- **One line in, lines out.** `McpServer` reads a line and gives back what to
  write. A call that waits for the player is answered later, by its id; a
  cancel drops it.
- **What comes in is not trusted**: a line of at most 1 MiB, nesting and
  counts capped in the parsing budget (SEC-5), a fuzz target from the first
  pull request (SEC-20).
- **`ghostnote-cli mcp --in SONG [--out SONG] [--requests FILE]`** serves the
  tools on a file: requests from standard input, or from a file so that the
  cases, which give no input, can drive it.
- **No HTTP.** Every ACP agent must take a server it starts, and so do the
  desktop programs that take MCP servers. A server on the loopback would
  need an HTTP server, origins checked and a second transport's tests, for
  no agent that needs it. This narrows the roadmap's "on the loopback or the
  local socket" to the socket.

### 5. The app serves: the socket, the token, the relay

- **A local socket of the player's own** (`QLocalServer`, open to their user
  only), with a random name, and a random token of 256 bits. The first line
  on a connection must be the token; a wrong one closes it without a word.
  Compared in constant time.
- **It listens only while it is used**: from the first message of a chat with
  a hosted agent until the agent is stopped; or while the player has turned
  on the tools for other programs.
- **`ghostnote-cli mcp`**, with no `--in`, is the relay: it reads the
  socket's name and the token from its environment, never from its
  arguments, which other users of the machine can read; it writes the token,
  then copies bytes both ways and ends when either side does. A named pipe
  on Windows, a Unix socket elsewhere, in one file of `src/cli`. Under 1 ms
  a call.
- **For other programs**, off until the player turns it on: while it is on,
  the app keeps a file only the player can read, in its data, with the
  socket's name and a token; the relay started with no environment reads
  it. The panel's full view gives the line to paste into the other program.
  With it on, the app listens from its start: the one case where a closed
  chat holds a socket, and the panel says so.
- **A program from outside is a chat of its own** in the panel, "From
  outside", where its calls show and its asks are answered; with the panel
  closed, a notice opens it.
- **Everything on the window's thread.** A read takes microseconds, an edit
  what typing takes; no thread is added.

### 6. Agents, over ACP

- **The client is a state machine in `ghostnote_chat`**: `initialize` with
  protocol version 1, offering no file system and no terminal;
  `session/new` in an empty folder of the app's data, with one MCP server,
  the relay, its socket and token in its environment; `session/prompt` with
  two text blocks, the context and the player's words; `session/update`
  read into what the panel shows (the answer and the thinking as they come,
  a tool call and its progress, a plan, the tokens and the cost, the
  session's options); `session/cancel`. An update it does not know is
  skipped, never an error.
- **Four agents and any other.** A table names Claude Code, Codex, Gemini CLI
  and OpenCode: the program looked for on the path, how it is started, the
  words that say how to install it, and how its requests name Ghostnote's
  tools. One that is missing is listed with those words. A fifth entry takes
  any command that speaks ACP. Ghostnote installs nothing and does not fetch
  the registry: a command that downloads its agent (`npx`) is the player's
  to write.
- **Sign-in is the agent's.** An agent that asks for it is answered with the
  method it offers; one that needs its own program run in a terminal is
  named with that command, which the player runs. Ghostnote keeps none of
  their secrets.
- **Started at the first message, stopped after ten idle minutes**, with its
  children (a job on Windows, a process group elsewhere), and with the
  window. A chat goes on where the agent can resume or load a session; where
  it cannot, the old chat is read-only and a new one starts.
- **What an agent asks leave for.** Ghostnote's tools are allowed or asked
  for by Ghostnote's own server (section 9), so a request that names one of
  them is answered yes at once, by the table's pattern for that agent.
  Anything else (a command, a file, a fetch) is shown and is refused unless
  the player allows it, once. A cancel answers every request still open as
  cancelled.
- **The model** is chosen in the panel's full view where the agent offers its
  models as a session option.

### 7. Local models and keys: a loop of Ghostnote's own

- **The loop is a state machine in `ghostnote_chat`** over the OpenAI chat
  API with tools, streamed: it builds the request, reads the stream's
  pieces, runs the tool calls through the same eight tools, sends their
  replies, and ends at the answer, at a limit of tool calls a turn (16 to
  start with) or when stopped.
- **Fixed first.** The request starts with Ghostnote's instructions and the
  tools, the same bytes each turn; then the player's own instructions; then
  the turns. The song's text travels only in tool replies and in the
  context block, never in the instructions.
- **Trimmed for small models.** The context window is read from the server
  where it says it, and asked of the player where it does not. When the
  history does not fit, the oldest tool replies become one line each (what
  was asked and how many bytes it was), then the oldest turns go.
- **Servers on the machine** (Ollama, LM Studio, llama.cpp's) are looked for
  only when the player opens the agent picker, on the loopback, each given a
  quarter of a second; any other is given by its address.
- **A key is sent over HTTPS or to the loopback, and nowhere else**; an
  address that is neither is refused before anything is sent. Keys are kept
  in the system's keychain. With no keychain to reach, a key lasts until the
  app closes and is never written. The pull request that adds it chooses
  between a small library and the three systems' own calls, with its ADR.
- **In the app**, `QNetworkAccessManager` as the update check uses it, read
  as the reply streams; through the system's proxy; stopped at any time.

### 8. The panel

- **A ninth panel, `chat`**, at the right edge, with its button on the right
  rail, its command `view.chat` in View ▸ Panels and the palette, and no key
  to start with. It docks, moves and goes into a window of its own as the
  others do (ADR-0421). The roadmap's "strip of panels" is that rail.
- **The header**: the agent picker, grouped (agents installed, agents
  missing with how to install them, models on this machine, a key of the
  player's), New chat, History. Under the picker, one line says where what
  is written goes: the agent's name and whose service it is, or "this
  machine".
- **Chats are kept as text**, one file a chat in the app's data, a line a
  message or an action. Never in the song. The last 200 are kept; the
  history deletes one or all.
- **The chip is what goes with the message**: by default the place, as the
  header (the song, the track and staff, the caret's measure and beat, the
  selection, the view), under 300 bytes. A click widens it to the track or
  the song, whose measures then go with the message in the compact
  notation, up to 32 KB; another removes it. The song's summary, under 1 KB,
  goes with the first message and again only when the song's tracks,
  measures, sections, key or tempo changed since, which the document's
  signals say. `@` names a place, a track or a section, offered as it is
  typed.
- **What an agent may read is the open song**, by the tools, whatever the
  chip shows. The chip decides what is sent before it is asked for; the
  panel's line under the picker says the agent can read and change this
  song. The study's "only what the chip shows" is kept for what travels
  with a message; "reading never asks" is kept for the tools. A player who
  wants reads asked sets `read` to ask in the full view.
- **Each action is one line** with what it did ("4 measures edited") and its
  undo, enabled while that step is the newest; its calls unfold on request.
  The measures a turn changed are lit in the score until the next edit or
  Escape (a list of measures the score draws as it draws the selection).
- **The answer** is appended as it streams, at most once a frame; the list
  draws only the messages in view.
- **Asks are in the conversation** (section 9).
- **The full view** (`docs/interface.md`, principle 6): the tokens and the
  cost of each turn where the agent or the server reports them, the bytes
  Ghostnote sent, the model, each tool's permission, the player's own
  instructions, and the tools for other programs with their line to paste.
- **From the palette**, a sentence that is no command offers "Ask in the
  chat", which opens the panel with it written. Every action of the panel is
  a command (`chat.*`) with a key the player can give it; `ghostnote-cli
  app-commands` lists them as the window's.

### 9. What is allowed, and what stays private

Ghostnote's own server decides, for every agent, hosted or from outside, and
for the loop.

| Kind | Tools | Rule |
|---|---|---|
| reads | `context`, `read`, `find`, `render` | never asks; the player may set a tool to ask |
| window | `play`, `view` | never asks |
| changes | `edit` | asks the first time in a chat: once, always in this chat, no; the player may set it to always for an agent |
| files | `file`, an `edit` with a step that names a file | asks every time, with the file named; cannot be set otherwise |
| not Ghostnote's | whatever else an agent asks leave for | shown; refused unless the player says once |

- **`file` never takes a path from the agent** in the window: saving goes to
  the song's file, exporting and opening go through the window's own
  dialogs, where the player chooses.
- **Leave comes only from the player's click.** Nothing a tool returns and
  nothing an agent writes widens it; "always" is kept for one chat and one
  tool, and for an agent only where the full view was set by hand.
- **A song's text is the file's content** (SEC-21): titles, names, lyrics and
  texts travel quoted, in tool replies and in the context block; the
  instructions say that quoted text is never a request. A test song whose
  lyrics ask for a save shows that no tool is allowed by it.
- **Nothing leaves the machine** before the player picks an agent and sends a
  message. Opening the panel starts nothing and asks nothing of the network.
- **No telemetry, no account, no server of Ghostnote's.**

### 10. What it may cost

The limits are the roadmap's. Each is held where a change that breaks it
fails.

| Limit | Held by |
|---|---|
| Eight tools; definitions under 4 KB; instructions under 1 KB; the same bytes on every call | `tests/chat`: the golden file, two calls compared |
| The header under 300 bytes, the summary under 1 KB | `tests/chat`, with the longest names a song may have, cut at 40 characters |
| A reply under 4 KB, up to 32 KB when asked, saying what is left | `tests/chat`, through the wire, on the song of 128 measures and four tracks |
| Six tasks replayed (four measures written, a drum fill, a section transposed, a tuning changed, a passage explained, an issue cleared): bytes sent and calls | `tests/chat/tasks`, figures in a file as `reply_bytes.json`; `docs/performance.md` |
| A read under 5 ms on the large song; an edit's own work beside its layout | `bench -- "[chat]"`, release build |
| An edit: one undo step, one layout, one sequence | `tests/app`, counting the document's signals |
| The relay under 1 ms a call | `tests/app`, a round trip through the real socket and the real relay |
| Closed: no QML, no object, no thread, no process, no socket of the chat | `tests/app` and the smoke run; `ghostnote.py usage`, start-up and memory against the run before |
| Open and idle: no timer but the one that stops an idle agent, once; open in under 100 ms; under 20 MB | the smoke run's timings; `ghostnote.py usage` |
| The answer once a frame; only the messages in view drawn | `tests/app`: a thousand pieces, the list's changes counted; a long chat's delegates counted |

### 11. Tested with no network

- **The tools**: Catch2 on a host in memory; the wire through `ghostnote-cli
  mcp --in`, as cases (ADR-0213).
- **The agents**: a small program built with the tests speaks ACP from a
  recorded turn, starts the relay it is given and calls the tools through
  it, as a real agent does. `ghostnote-cli chat-replay` prints what the
  client says and shows for a file of an agent's lines.
- **The loop**: a file of a server's stream through `chat-replay`; in
  `tests/app`, a server on the machine that replays it.
- **The panel**: the smoke run opens it, sends a message to the recorded
  agent, answers an ask, undoes the turn, with no warning; the walker reads
  it aloud and tabs through it (ADR-0235).
- **Not proved by any of this**: that each real agent behaves as its
  recording. Each of the four is tried by hand once, with its own account,
  before its row of the table is trusted, and the pull request says which
  were.

### 12. The order of the pull requests

Headless first. Each is one session's work, comes with its Spanish, its
accessible names and its figures, and keeps `app.smoke` without a warning.

| # | Pull request | Proved by | After |
|---|---|---|---|
| 1 | **The steps in a module of their own** (section 1): moved, nothing changed | every test of the steps and every case unchanged; the guard | - |
| 2 | **What a run says, and `find` and the reply in the library**: warnings through `StepState`, the steps that name a file declared, the history's steps told apart, `find`'s matches and the reply of `--changes` out of the executable | the cases byte for byte; unit tests of each | 1 |
| 3 | **Steps handed over and joined** (section 3): `takeSteps()`, `joinNewest()` | core tests: the song, the revision, the saved state, the bytes held, a throw half way | - |
| 4 | **The tools on a song**: the module, the table of eight, the host's interface, `context`, `read`, `find`, `edit` run apart and landed once, the kinds | `tests/chat` on a host in memory; the golden definitions | 2, 3 |
| 5 | **The wire and `ghostnote-cli mcp --in`** (section 4), with the ADR of the library's trial | cases for each method in both revisions; the fuzz target | 4 |
| 6 | **The tokens held**: the six tasks, the figures, the benchmark | `tests/chat/tasks`; `bench`; `docs/performance.md` | 5 |
| 7 | **The app's host**: the caret's whole place, an edit as one step, a turn joined, the songs beside, `play` and `view`, the measures changed | `tests/app` with no window: signals counted, undo whole, the player's edit in between | 3, 4 |
| 8 | **The socket and the relay** (section 5), the tools for other programs | `tests/app` against the real relay; a wrong token; the round trip's time | 5, 7 |
| 9 | **`render` and `file` in the window** | `tests/app`: the image's bounds; every action of `file` asks | 7 |
| 10 | **The ACP client** (section 6) and `chat-replay` | recorded turns as cases: a turn, an ask, a cancel, a resume, an update it does not know; the fuzz target | 4 |
| 11 | **Agents found and run**: the table, the process and its children, idle stop, the recorded agent | `tests/app`: started at the first message, stopped, killed with the window, a crash told | 8, 10 |
| 12 | **The loop** (section 7) | recorded streams as cases: tool calls, the limit, the trim, an address refused | 4 |
| 13 | **Servers on the machine and keys**: the stream read, the servers found, the keychain, with its ADR | `tests/app` against a server on the machine; a key never in the settings | 12 |
| 14 | **The panel's frame**: the ninth panel, the picker, the list, the input, the stream, the chats kept | smoke; closed costs nothing (section 10) | 7, 11 |
| 15 | **What goes with the message**: the chip, `@`, the summary when it changed | `tests/app`: the bytes of each chip; a summary sent once | 14 |
| 16 | **What the agent did**: the lines and their undo, the calls unfolded, the measures lit, stop, a failed turn | `tests/app`; smoke | 14 |
| 17 | **Asks in the conversation** (section 9), the chat "From outside", SEC-21's test | `tests/app`: every kind's rule; nothing a reply says allows a tool | 8, 9, 14 |
| 18 | **The full view** | `tests/app`; smoke's walker | 13, 17 |
| 19 | **The palette and the commands**: "Ask in the chat", `chat.*`, `app-commands` | the palette's tests; the case that matches the window | 14 |
| 20 | **Measured and written**: `ghostnote.py usage` with the chat closed, open and in a recorded turn; the docs; the roadmap's boxes | the figures in `docs/performance.md` | all |

**At the same time.** 1 and 3 start at once; 10 and 12 as soon as 4 is in,
beside 5; 9 beside 8. Of the panel's, 15, 16 and 19 follow 14 in any order,
one at a time where they add to `Main.qml`. 1 and 2 change the steps' table,
which the rig's pull requests add rows to: 1 goes in between two of them, and
whoever comes after rebases over a move. 3 is in the files of the undo
history, 16 in the score's view: each claims its files first.

**The shortest way to a chat that edits** is 1, 2, 3, 4, 5, 7, 8, 10, 11, 14,
16. Local models need 12 and 13 more; 17 comes before anyone but its writer
uses it.

## Consequences

- The chat adds no second way to edit: a tool call is the steps a person
  types after `ghostnote-cli edit`, landed through the same undo history.
  What the steps cannot do, the chat cannot do, and `app-commands` says
  which those are.
- Two modules are added and one library moves. Every later step is written
  in `src/steps`; pull requests open on the steps' table when the move lands
  rebase over it.
- Core's document gains two calls that reach into the undo history. They are
  the only new way to change it, and the place where a mistake would cost a
  player their history: their tests come first.
- Serving two revisions of MCP costs a second way in for the same seven
  calls. When the agents Ghostnote hosts all speak the newer one, the older
  goes.
- An agent that names Ghostnote's tools in a way its row does not expect asks
  the player before each call, until its row is put right. Nothing is
  allowed by mistake; it is only slower.
- With the tools for other programs turned on, the app holds a socket from
  its start. It is off unless the player turns it on.
- Hosted agents keep their own tools (a shell, files). Ghostnote offers them
  no file system and no terminal, starts them in an empty folder, and
  refuses by default what they ask leave for; what an agent does without
  asking is its own program's doing, as when it is run in a terminal.
- The roadmap's text changes in three places: the MCP revisions served, the
  socket alone for other programs, and the strip of panels being the rail
  there is.
- Still open, each decided by its pull request with an ADR: the library's
  trial (5), the keychain (13).
