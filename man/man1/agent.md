# AGENT(1)

## NAME

agent - a small coding agent that talks to an OpenAI-compatible endpoint

## SYNOPSIS

    pkg install agent
    agent [-y] [-P profile] [-m model] [-u url] [-c tokens] [-e effort]
          [-a api] [-r [id]] [--rounds n] [--log file] [task ...]

## DESCRIPTION

**agent** sends a task to an OpenAI-compatible `/chat/completions`
(default) or `/responses` endpoint and lets the model work in the
current directory through four tools:

- **sh** runs a command line with /bin/sh. Its standard input is
  empty; its output (standard output and error together, the first
  12000 characters' worth from each end) and its exit status go back
  to the model.
- **read** gives a text file with line numbers, a page at a time:
  *limit* lines (default 200) from line *offset* (default 1), lines
  longer than 500 characters cut, and where the rest begins.
- **write** writes a whole file, making its directory when missing.
- **edit** replaces a text that occurs exactly once in a file.

It streams what the model says and each tool call with the first lines
of its result, and goes on until the model answers without calling a
tool (at most 100 rounds of tools for one task by default, see
**--rounds**; full-screen mode asks whether to go on); then it shows the answer's token count, elapsed time and speed, and
how much of the context the conversation takes.

Its instructions tell the model how to use the tools (input is empty,
so nothing interactive works; read before edit, and copy *old* without
the line numbers) and what trinix has (POSIX sh, cc, make, ty, the
usual tools, pkg; Git is a package). They direct the model to read
/usr/share/doc/AGENTS.md, the system's programming guide, before writing code.

With *task* words, agent does that task and ends. Without them it reads
tasks a line at a time, keeping the conversation, until an empty line
or the end of its input. When the directory has an AGENTS.md, the
model gets it with its instructions.

Before each call of sh, write and edit agent shows it and asks `run
it? [y/n/a]`: y runs it, a runs it and every later one without asking,
anything else declines it (the model is told). read does not ask. With
-y it never asks: use that in a jail (`mkjail -n NAME`, `jexec NAME pkg
install agent`, then `jexec NAME agent -y ...`), where what the model
runs cannot reach the rest of the system.

### Full-screen mode

Without a task or -y, when both input and output are terminals, agent
opens an alternate screen. The conversation scrolls above the input;
tool results show three lines with the remaining line count. The status
line, in inverse video, gives the model, API, effort when set, endpoint,
estimated context usage of -c, the streaming speed while an answer
arrives, and state. While a request or a tool runs it ends in `Esc
stops`. A first line names the keys. PgUp/PgDn scroll, Up/Down recall
input history kept across runs, and Left/Right, Home/End,
Backspace/Delete and Ctrl-U/K edit the input. y/n/a answers a tool
permission question with one key. Ctrl-T cycles the newest thinking
block through folded, hidden and whole. Resizing redraws the screen.

The input line stays live while the model or a tool works. Text typed
then can be edited as usual; Enter queues it and marks it as queued,
and it is sent when the current task ends. Escape or Ctrl-C cancels the
current task everywhere: while an answer is pending, while
the answer streams, at a tool permission question, and while an sh
command runs. A running command's process group gets TERM and, after a
short grace, KILL. The interrupted exchange is removed from the
conversation; completed tools are not undone. Typed input is left in
the line. Escape at an empty prompt does nothing. Ctrl-D or an empty
Enter exits. Terminal modes and the previous screen are restored on
exit and terminating signals. With a task, -y, or redirected input or
output, agent keeps its plain line interface and Ctrl-C cancellation.

A line that starts with / is a command for agent, not a task:

- **/help**: the keys and the commands.
- **/ai** [*name*]: list the configuration profiles, marking the
  current one with `*`; with a name, switch to that profile for the
  rest of the session. Keys are never shown.
- **/model** [*name*|*number*]: without a word, fetch `/models` and
  list the endpoint's model ids, numbered from 1, marking the current
  one with `*`. Select by name or by number in the last displayed list.
  A failed fetch reports the HTTP status and endpoint message and keeps
  the current model.
- **/url** [*url*], **/context** [*tokens*]: change what -u and -c set
  (without a word: show it).
- **/auto** [**on**|**off**]: run tools without asking, as -y, or ask
  again.
- **/theme** [**dark**|**light**]: colors for a terminal with a dark or a
  light background (without a word: switch). Dark is the default.
- **/think** [**show**|**fold**|**hide**]: show reasoning in full,
  fold it to its first lines once the answer starts, or hide it.
  Without a word, cycle the newest block. **/save** keeps the setting
  in the profile.
- **/effort** [*effort*]: show or set reasoning effort: none, minimal,
  low, medium, high or xhigh. When set it appears in the status line.
- **/api** [**chat**|**responses**]: show or select the API, as -a.
- **/sessions**: list saved sessions, newest first, numbered with their
  id, start time (Unix seconds), directory and first task line.
- **/resume** *number*|*id*: restore a session's messages, profile when it still exists,
  endpoint, model, API and effort, and redraw its transcript. Numbers refer to
  the last /sessions list. The working directory does not change.
- **/new**: start a fresh session and clear the screen, keeping the
  current settings. **/clear** is an alias; neither deletes the old
  session.
- **/demo**: show each kind of line and a question, sending nothing.
- **/quit**: leave, as Ctrl-D.

### Thinking and speed

Endpoints that stream reasoning as `reasoning_content` or `reasoning`
chat-completions deltas, and Responses API reasoning summaries, show it
in a labelled, indented thinking block apart from the answer. In
full-screen mode it folds to a few lines when the answer starts;
`/think` or Ctrl-T opens or hides it, and a profile's `thinking`
setting is `show`, `fold` (the default) or `hide`. Hidden reasoning
takes no screen room. It is stored only for display and replay: it is
not sent back to the model and is not counted in the context estimate.

Answers stream as server-sent events. The status line shows tokens per
second while text arrives: from the stream's usage when present, else
an estimate marked with `~`. Each completed answer is followed by its
token count, elapsed time and rate, and --log records the same numbers.

### The context

agent knows the conversation's size in tokens from the usage each
answer reports (without it, a token per three characters). Past three
quarters of the context (-c) it drops the output of older tool calls,
all but those of the last four messages, and then whole older tasks,
and says so; the model sees `[the output was dropped to save
context]` in their place. When the endpoint answers that the context
is exceeded, agent drops all output but the newest and older tasks,
and asks once more.

## OPTIONS

- **-P** *profile*, **--profile** *profile*: select a profile from
  ~/.config/agent/config.json before the other options apply. An
  unknown profile exits 2.
- **-a** *api*: chat (default) or responses. Responses sends instructions,
  message input and flat function tools; effort uses reasoning.effort.
  Reasoning output items, including encrypted content, are replayed
  with tool calls and outputs. Requests use store=false rather than
  previous_response_id so context dropping and saved sessions do not
  depend on server-side conversation storage.
- **-r** [*id* | *n*]: resume a saved session: by its id (its file's
  name under ~/.local/share/agent/sessions without .json), by its
  number in /sessions' list (newest first), or with neither the newest
  one started in this directory, else the newest of all (agent says
  where it was started). Restores its endpoint, model, API and effort
  in place of those options. To omit the id before a task, put another
  option after -r: `agent -r -y continue`. With no task it resumes in
  the normal full-screen or line mode. An unknown id, a number out of
  range, or no saved session at all exits 2.
- **-e** *effort*: reasoning effort (none, minimal, low, medium, high or
  xhigh). Unset by default: no reasoning_effort field is sent. Some
  models require none for tools on chat completions; the HTTP 400
  diagnostic suggests /effort none or /api responses.
- **-y**: run the calls without asking.
- **-m** *model*: the model's name (default `$OPENAI_MODEL`, else
  gpt-4.1-mini). `-m list` prints the numbered endpoint models in plain
  mode and exits without sending a task.
- **-u** *url*: the endpoint's base, to which `/chat/completions` or
  `/responses` is added (default `$OPENAI_BASE_URL`, else
  https://api.openai.com/v1).
  `http://` or `https://` (TLS 1.3, checked against
  /etc/ssl/certs/ca-certificates.crt).
- **-c** *tokens*: the model's context, 1000 or more (default
  `$AGENT_CONTEXT`, else 32768).

- **--rounds** *n*: stop a task after *n* rounds of tools (default
  100, or the profile's `rounds`; 0 for no limit). Full-screen mode
  asks whether to go on for *n* more instead of stopping.
- **--log** *file*: append JSON objects, one per line. Each has a random
  session id, a Unix timestamp in seconds, an event name, a data string
  and a numeric status. Request data is the JSON body without HTTP
  headers (empty for a models GET); answer data is the endpoint body
  (status is HTTP status).
  Tool data is JSON containing id, name, arguments and result, with its
  exit status (0 for successful file tools, 1 for errors or declined
  calls). Speed data is JSON containing tokens, milliseconds,
  tokens_per_second and whether the token count was estimated. Outcome
  data is finished, rounds_limit, endpoint_failed or
  cancelled, with the corresponding exit status. All tasks in one
  conversation share a session id (the random suffix of the saved
  session's id, also kept on resume). The API key is redacted. Log files may
  still contain source code and command output; keep them private.

## EXIT STATUS

In plain modes: 0 when the model finishes without tool calls; 2 for
usage, an invalid URL or invalid configuration; 3 when the round
limit is reached; 4 for HTTP, JSON or network failure; 5 when cancelled
with Ctrl-C. Reading tasks from input stops on the first nonzero
outcome. Full-screen mode reports task failures and stays open.

## ENVIRONMENT

- **OPENAI_API_KEY**: sent as `Authorization: Bearer` when set. A
  local server (llama.cpp's, for one) usually needs none. jexec(8)
  without -l passes the environment on, so the key need not appear on
  a command line.
- **OPENAI_BASE_URL**, **OPENAI_MODEL**, **AGENT_CONTEXT**: the
  defaults of -u, -m and -c.

From inside the emulator the host is 10.0.2.2: a server on the host's
port 8080 is `-u http://10.0.2.2:8080/v1`.

## FILES

`~/.config/agent/config.json` holds a selected profile name, the
theme, and named profiles with url, model, api, effort, context,
thinking and key settings; see agent.conf(5). Precedence is built-in defaults,
the selected profile, environment, then -u/-m/-c/-e/-a. A file
containing any key must not have any group or other permissions; use
`chmod 600`. An unsafe key file is refused even if the environment
overrides it. Keys are never shown in diagnostics. When the JSON file
is absent, the old key-value `~/.config/agent/config` is read as the
profile `default` and left in place.

In full-screen mode, **/ai** lists or switches profiles. **/save**
writes the current url, model, api, context, theme, thinking mode and
effort (when set) into the current profile, mode 600. It preserves a key already in
that profile and the other profiles, but never copies a key from the
environment into it.

`~/.local/share/agent/history` holds the input history of full-screen
mode, one line per entry, mode 600. It is rewritten as each line is
submitted, keeps the newest 1000 entries, and is read when agent starts.
Lines beginning with a space are not kept.

`~/.local/share/agent/sessions/` holds a JSON file per conversation,
updated atomically as messages arrive and tools finish. Files have
mode 600; API keys are never stored. The newest 100 sessions are kept;
saving removes older ones. They contain source and tool output: keep
the directory private. Restored messages include tool calls and
results, not just the visible transcript; context dropping still
applies. After an interrupted save, unmatched calls get an interruption
result on resume, never an automatic rerun. See agent-session(5).

## NOTES

agent is a Tryton program (pkg/src/agent/agent.ty in the sources) and
runs under CPython too (`python3 tests/ty/pyrun.py
pkg/src/agent/agent.ty` loads the terminal module twin on the host). Tryton v1 has no floats and no JSON of mixed
types, so the answers are scanned by hand; text beyond code point 9841
(most emoji) arrives as `?`. Reasoning that endpoints send as
reasoning_content or reasoning chat deltas, or as Responses reasoning
summaries, is shown apart from the answer and never sent back as
plaintext. In plain output, streamed reasoning cannot be folded away
retroactively; use thinking hide there when it is unwanted.

## EXAMPLES

    pkg install agent
    export OPENAI_API_KEY=...
    agent "write a C program that prints the primes below 100, build it and run it"

    mkjail -n code
    jexec code pkg install agent
    jexec code sh -c 'cd /root && agent -y -c 8192 -u http://10.0.2.2:8080/v1'

## SEE ALSO

ty(1), sh(1), timeout(1), agent.conf(5), agent-log(5), pkg(8), jail(8), mkjail(8)
